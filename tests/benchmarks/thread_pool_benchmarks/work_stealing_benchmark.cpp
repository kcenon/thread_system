/*****************************************************************************
SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Copyright (c) 2024, 🍀☀🌕🌥 🌊
All rights reserved.
*****************************************************************************/

/**
 * @file work_stealing_benchmark.cpp
 * @brief Benchmarks for work-stealing scheduler performance
 *
 * Tests various workload patterns to measure work-stealing effectiveness:
 * - Uniform load distribution
 * - Uneven load (90/10 split)
 * - Producer-consumer patterns
 * - Queue contention comparison
 */

#include <benchmark/benchmark.h>
#include <kcenon/thread/core/thread_pool.h>
#include <kcenon/thread/core/thread_worker.h>
#include <kcenon/thread/core/callback_job.h>
#include <kcenon/thread/core/worker_policy.h>
#include <kcenon/thread/pool_policies/work_stealing_pool_policy.h>
#include <kcenon/thread/utils/formatter.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <random>
#include <vector>

using namespace kcenon::thread;
using namespace std::chrono_literals;

// Simulate varying amounts of work
static void do_work(int iterations) {
    volatile int64_t sum = 0;
    for (int i = 0; i < iterations; ++i) {
        sum += i * i;
    }
}

/**
 * @brief Benchmark uniform workload with work-stealing disabled (baseline)
 */
static void BM_UniformLoad_NoStealing(benchmark::State& state) {
    const size_t num_workers = state.range(0);
    const size_t num_jobs = state.range(1);

    for (auto _ : state) {
        auto pool = std::make_shared<thread_pool>("uniform_no_steal");

        // Disable work-stealing
        worker_policy policy;
        policy.enable_work_stealing = false;
        pool->set_worker_policy(policy);

        for (size_t i = 0; i < num_workers; ++i) {
            pool->enqueue(std::make_unique<thread_worker>());
        }
        pool->start();

        std::atomic<size_t> completed{0};

        for (size_t i = 0; i < num_jobs; ++i) {
            pool->enqueue(std::make_unique<callback_job>([&completed]() -> kcenon::common::VoidResult {
                do_work(1000);
                completed++;
                return kcenon::common::ok();
            }));
        }

        // Wait for completion
        while (completed < num_jobs) {
            std::this_thread::yield();
        }

        pool->stop();
    }

    state.SetItemsProcessed(state.iterations() * num_jobs);
}

/**
 * @brief Benchmark uniform workload with work-stealing enabled
 */
static void BM_UniformLoad_WithStealing(benchmark::State& state) {
    const size_t num_workers = state.range(0);
    const size_t num_jobs = state.range(1);

    for (auto _ : state) {
        auto pool = std::make_shared<thread_pool>("uniform_steal");

        // Enable work-stealing
        worker_policy policy;
        policy.enable_work_stealing = true;
        policy.victim_selection = steal_policy::random;
        pool->set_worker_policy(policy);

        for (size_t i = 0; i < num_workers; ++i) {
            pool->enqueue(std::make_unique<thread_worker>());
        }
        pool->start();

        std::atomic<size_t> completed{0};

        for (size_t i = 0; i < num_jobs; ++i) {
            pool->enqueue(std::make_unique<callback_job>([&completed]() -> kcenon::common::VoidResult {
                do_work(1000);
                completed++;
                return kcenon::common::ok();
            }));
        }

        // Wait for completion
        while (completed < num_jobs) {
            std::this_thread::yield();
        }

        pool->stop();
    }

    state.SetItemsProcessed(state.iterations() * num_jobs);
}

/**
 * @brief Benchmark uneven workload (90% small, 10% large jobs) without stealing
 */
static void BM_UnevenLoad_NoStealing(benchmark::State& state) {
    const size_t num_workers = state.range(0);
    const size_t num_jobs = state.range(1);

    for (auto _ : state) {
        auto pool = std::make_shared<thread_pool>("uneven_no_steal");

        worker_policy policy;
        policy.enable_work_stealing = false;
        pool->set_worker_policy(policy);

        for (size_t i = 0; i < num_workers; ++i) {
            pool->enqueue(std::make_unique<thread_worker>());
        }
        pool->start();

        std::atomic<size_t> completed{0};
        std::mt19937 rng(42);

        for (size_t i = 0; i < num_jobs; ++i) {
            // 90% small jobs, 10% large jobs
            int work_size = (rng() % 10 < 9) ? 100 : 10000;

            pool->enqueue(std::make_unique<callback_job>([&completed, work_size]() -> kcenon::common::VoidResult {
                do_work(work_size);
                completed++;
                return kcenon::common::ok();
            }));
        }

        while (completed < num_jobs) {
            std::this_thread::yield();
        }

        pool->stop();
    }

    state.SetItemsProcessed(state.iterations() * num_jobs);
}

/**
 * @brief Benchmark uneven workload with work-stealing enabled
 */
static void BM_UnevenLoad_WithStealing(benchmark::State& state) {
    const size_t num_workers = state.range(0);
    const size_t num_jobs = state.range(1);

    for (auto _ : state) {
        auto pool = std::make_shared<thread_pool>("uneven_steal");

        worker_policy policy;
        policy.enable_work_stealing = true;
        policy.victim_selection = steal_policy::adaptive;  // Best for uneven loads
        pool->set_worker_policy(policy);

        for (size_t i = 0; i < num_workers; ++i) {
            pool->enqueue(std::make_unique<thread_worker>());
        }
        pool->start();

        std::atomic<size_t> completed{0};
        std::mt19937 rng(42);

        for (size_t i = 0; i < num_jobs; ++i) {
            // 90% small jobs, 10% large jobs
            int work_size = (rng() % 10 < 9) ? 100 : 10000;

            pool->enqueue(std::make_unique<callback_job>([&completed, work_size]() -> kcenon::common::VoidResult {
                do_work(work_size);
                completed++;
                return kcenon::common::ok();
            }));
        }

        while (completed < num_jobs) {
            std::this_thread::yield();
        }

        pool->stop();
    }

    state.SetItemsProcessed(state.iterations() * num_jobs);
}

/**
 * @brief Compare different steal policies
 */
static void BM_StealPolicy_Random(benchmark::State& state) {
    const size_t num_workers = 4;
    const size_t num_jobs = 1000;

    for (auto _ : state) {
        auto pool = std::make_shared<thread_pool>("steal_random");

        worker_policy policy;
        policy.enable_work_stealing = true;
        policy.victim_selection = steal_policy::random;
        pool->set_worker_policy(policy);

        for (size_t i = 0; i < num_workers; ++i) {
            pool->enqueue(std::make_unique<thread_worker>());
        }
        pool->start();

        std::atomic<size_t> completed{0};
        for (size_t i = 0; i < num_jobs; ++i) {
            pool->enqueue(std::make_unique<callback_job>([&completed]() -> kcenon::common::VoidResult {
                do_work(500);
                completed++;
                return kcenon::common::ok();
            }));
        }

        while (completed < num_jobs) {
            std::this_thread::yield();
        }

        pool->stop();
    }

    state.SetItemsProcessed(state.iterations() * num_jobs);
}

static void BM_StealPolicy_RoundRobin(benchmark::State& state) {
    const size_t num_workers = 4;
    const size_t num_jobs = 1000;

    for (auto _ : state) {
        auto pool = std::make_shared<thread_pool>("steal_rr");

        worker_policy policy;
        policy.enable_work_stealing = true;
        policy.victim_selection = steal_policy::round_robin;
        pool->set_worker_policy(policy);

        for (size_t i = 0; i < num_workers; ++i) {
            pool->enqueue(std::make_unique<thread_worker>());
        }
        pool->start();

        std::atomic<size_t> completed{0};
        for (size_t i = 0; i < num_jobs; ++i) {
            pool->enqueue(std::make_unique<callback_job>([&completed]() -> kcenon::common::VoidResult {
                do_work(500);
                completed++;
                return kcenon::common::ok();
            }));
        }

        while (completed < num_jobs) {
            std::this_thread::yield();
        }

        pool->stop();
    }

    state.SetItemsProcessed(state.iterations() * num_jobs);
}

static void BM_StealPolicy_Adaptive(benchmark::State& state) {
    const size_t num_workers = 4;
    const size_t num_jobs = 1000;

    for (auto _ : state) {
        auto pool = std::make_shared<thread_pool>("steal_adaptive");

        worker_policy policy;
        policy.enable_work_stealing = true;
        policy.victim_selection = steal_policy::adaptive;
        pool->set_worker_policy(policy);

        for (size_t i = 0; i < num_workers; ++i) {
            pool->enqueue(std::make_unique<thread_worker>());
        }
        pool->start();

        std::atomic<size_t> completed{0};
        for (size_t i = 0; i < num_jobs; ++i) {
            pool->enqueue(std::make_unique<callback_job>([&completed]() -> kcenon::common::VoidResult {
                do_work(500);
                completed++;
                return kcenon::common::ok();
            }));
        }

        while (completed < num_jobs) {
            std::this_thread::yield();
        }

        pool->stop();
    }

    state.SetItemsProcessed(state.iterations() * num_jobs);
}

namespace {

// Complete 4-ary tree of depth 6: (4^7 - 1) / 3 = 5,461 fine-grained tasks,
// all nested-enqueued except the single root task.
constexpr int kForkJoinDepth = 6;
constexpr std::size_t kForkJoinFanout = 4;
constexpr std::size_t kForkJoinTotalTasks = 5461;

struct ForkJoinContext {
    thread_pool& pool;
    int work_iterations;
    std::atomic<std::size_t> completed{0};
    std::mutex done_mutex;
    std::condition_variable done_cv;
};

void run_fork_join_node(ForkJoinContext* ctx, int depth)
{
    if (depth > 0) {
        const int child_depth = depth - 1;
        for (std::size_t i = 0; i < kForkJoinFanout; ++i) {
            (void)ctx->pool.enqueue(std::make_unique<callback_job>(
                [ctx, child_depth]() -> kcenon::common::VoidResult {
                    run_fork_join_node(ctx, child_depth);
                    return kcenon::common::ok();
                }));
        }
    }

    do_work(ctx->work_iterations);
    if (ctx->completed.fetch_add(1, std::memory_order_acq_rel) + 1 == kForkJoinTotalTasks) {
        std::lock_guard<std::mutex> lock(ctx->done_mutex);
        ctx->done_cv.notify_one();
    }
}

void execute_fork_join_iteration(thread_pool& pool, int work_iterations)
{
    ForkJoinContext ctx{pool, work_iterations};

    (void)pool.enqueue(std::make_unique<callback_job>(
        [ctx_ptr = &ctx]() -> kcenon::common::VoidResult {
            run_fork_join_node(ctx_ptr, kForkJoinDepth);
            return kcenon::common::ok();
        }));

    std::unique_lock<std::mutex> lock(ctx.done_mutex);
    ctx.done_cv.wait(lock, [&ctx]() {
        return ctx.completed.load(std::memory_order_acquire) >= kForkJoinTotalTasks;
    });
}

} // namespace

/**
 * @brief Benchmark fine-grained recursive fork-join fan-out without work-stealing
 */
static void BM_NestedForkJoin_NoStealing(benchmark::State& state) {
    const size_t num_workers = static_cast<size_t>(state.range(0));
    const int work_iterations = static_cast<int>(state.range(1));

    auto pool = std::make_shared<thread_pool>("fork_join_no_steal");
    for (size_t i = 0; i < num_workers; ++i) {
        (void)pool->enqueue(std::make_unique<thread_worker>());
    }
    (void)pool->start();

    for (auto _ : state) {
        execute_fork_join_iteration(*pool, work_iterations);
    }

    (void)pool->stop();
    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()) *
                            static_cast<int64_t>(kForkJoinTotalTasks));
}

/**
 * @brief Benchmark fine-grained recursive fork-join fan-out with local_deque work-stealing
 */
static void BM_NestedForkJoin_WithStealing(benchmark::State& state) {
    const size_t num_workers = static_cast<size_t>(state.range(0));
    const int work_iterations = static_cast<int>(state.range(1));

    auto pool = std::make_shared<thread_pool>("fork_join_steal");
    worker_policy policy;
    policy.enable_work_stealing = true;
    policy.victim_selection = steal_policy::adaptive;
    policy.max_steal_attempts = 4;
    policy.steal_backoff = std::chrono::microseconds(10);
    pool->add_policy(std::make_unique<work_stealing_pool_policy>(policy));

    for (size_t i = 0; i < num_workers; ++i) {
        (void)pool->enqueue(std::make_unique<thread_worker>());
    }
    (void)pool->start();

    auto* ws = pool->find_policy<work_stealing_pool_policy>("work_stealing_pool_policy");
    if (ws) {
        ws->reset_stats();
    }

    for (auto _ : state) {
        execute_fork_join_iteration(*pool, work_iterations);
    }

    if (ws) {
        state.counters["local_pops"] = benchmark::Counter(
            static_cast<double>(ws->get_local_pops()),
            benchmark::Counter::kAvgIterations);
        state.counters["successful_steals"] = benchmark::Counter(
            static_cast<double>(ws->get_successful_steals()),
            benchmark::Counter::kAvgIterations);
        state.counters["jobs_stolen"] = benchmark::Counter(
            static_cast<double>(ws->get_jobs_stolen()),
            benchmark::Counter::kAvgIterations);
    }

    (void)pool->stop();
    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()) *
                            static_cast<int64_t>(kForkJoinTotalTasks));
}

// Register benchmarks
BENCHMARK(BM_UniformLoad_NoStealing)
    ->Args({4, 1000})
    ->Args({8, 1000})
    ->Args({4, 10000})
    ->Unit(benchmark::kMillisecond);

BENCHMARK(BM_UniformLoad_WithStealing)
    ->Args({4, 1000})
    ->Args({8, 1000})
    ->Args({4, 10000})
    ->Unit(benchmark::kMillisecond);

BENCHMARK(BM_UnevenLoad_NoStealing)
    ->Args({4, 1000})
    ->Args({8, 1000})
    ->Unit(benchmark::kMillisecond);

BENCHMARK(BM_UnevenLoad_WithStealing)
    ->Args({4, 1000})
    ->Args({8, 1000})
    ->Unit(benchmark::kMillisecond);

BENCHMARK(BM_StealPolicy_Random)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_StealPolicy_RoundRobin)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_StealPolicy_Adaptive)->Unit(benchmark::kMillisecond);

BENCHMARK(BM_NestedForkJoin_NoStealing)
    ->Args({4, 800})
    ->Args({4, 1500})
    ->Args({4, 3000})
    ->Args({8, 800})
    ->Args({8, 1500})
    ->Args({8, 3000})
    ->UseRealTime()
    ->Unit(benchmark::kMillisecond);

BENCHMARK(BM_NestedForkJoin_WithStealing)
    ->Args({4, 800})
    ->Args({4, 1500})
    ->Args({4, 3000})
    ->Args({8, 800})
    ->Args({8, 1500})
    ->Args({8, 3000})
    ->UseRealTime()
    ->Unit(benchmark::kMillisecond);

BENCHMARK_MAIN();
