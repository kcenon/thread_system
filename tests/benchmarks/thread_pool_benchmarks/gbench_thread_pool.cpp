// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file gbench_thread_pool.cpp
 * @brief Google Benchmark tests for thread pool
 */

#include <benchmark/benchmark.h>
#include <kcenon/common/patterns/result.h>
#include <kcenon/thread/adapters/adaptive_queue_adapter.h>
#include <kcenon/thread/adapters/lockfree_queue_adapter.h>
#include <kcenon/thread/core/error_handling.h>
#include <kcenon/thread/core/thread_pool.h>
#include <kcenon/thread/core/thread_worker.h>
#include <kcenon/thread/core/callback_job.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using namespace kcenon::thread;

// Helper function to create thread pool with workers
static std::shared_ptr<thread_pool> create_pool_with_workers(
    size_t worker_count,
    std::unique_ptr<pool_queue_adapter_interface> adapter = nullptr) {
    auto pool = adapter
        ? std::make_shared<thread_pool>("benchmark_pool", std::move(adapter))
        : std::make_shared<thread_pool>("benchmark_pool");

    std::vector<std::unique_ptr<thread_worker>> workers;
    workers.reserve(worker_count);
    for (size_t i = 0; i < worker_count; ++i) {
        workers.push_back(std::make_unique<thread_worker>());
    }

    (void)pool->enqueue_batch(std::move(workers));
    return pool;
}

// Benchmark thread pool creation
static void BM_ThreadPoolCreation(benchmark::State& state) {
    const size_t worker_count = state.range(0);
    
    for (auto _ : state) {
        auto pool = create_pool_with_workers(worker_count);
        benchmark::DoNotOptimize(pool);
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_ThreadPoolCreation)->Arg(1)->Arg(2)->Arg(4)->Arg(8)->Arg(16);

// Benchmark empty job submission
static void BM_EmptyJobSubmission(benchmark::State& state) {
    const size_t worker_count = state.range(0);
    auto pool = create_pool_with_workers(worker_count);
    pool->start();
    
    for (auto _ : state) {
        auto job = std::make_unique<callback_job>([]() -> kcenon::common::VoidResult {
            return kcenon::common::ok();
        });
        auto result = pool->enqueue(std::move(job));
        benchmark::DoNotOptimize(result);
    }
    
    pool->stop();
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_EmptyJobSubmission)->Arg(1)->Arg(2)->Arg(4)->Arg(8);

// Benchmark job throughput
static void BM_JobThroughput(benchmark::State& state) {
    const size_t num_workers = state.range(0);
    const size_t job_duration_us = state.range(1);
    
    auto pool = create_pool_with_workers(num_workers);
    pool->start();
    
    std::atomic<size_t> jobs_completed{0};
    
    for (auto _ : state) {
        auto job = std::make_unique<callback_job>([&jobs_completed, job_duration_us]() -> kcenon::common::VoidResult {
            if (job_duration_us > 0) {
                auto start = std::chrono::high_resolution_clock::now();
                while (std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::high_resolution_clock::now() - start).count() < job_duration_us) {
                    // Busy wait
                }
            }
            jobs_completed.fetch_add(1);
            return kcenon::common::ok();
        });
        pool->enqueue(std::move(job));
    }
    
    // Wait for all jobs to complete
    pool->stop();
    
    state.SetItemsProcessed(jobs_completed.load());
    state.counters["jobs/sec"] = benchmark::Counter(jobs_completed.load(), benchmark::Counter::kIsRate);
}
// Workers x Job duration (microseconds)
BENCHMARK(BM_JobThroughput)->Args({1, 0})->Args({2, 0})->Args({4, 0})->Args({8, 0})
                           ->Args({8, 1})->Args({8, 10})->Args({8, 100})->Args({8, 1000});

// Benchmark batch job submission
static void BM_BatchJobSubmission(benchmark::State& state) {
    const size_t num_workers = state.range(0);
    const size_t batch_size = state.range(1);
    
    auto pool = create_pool_with_workers(num_workers);
    pool->start();
    
    for (auto _ : state) {
        std::vector<std::unique_ptr<job>> batch;
        batch.reserve(batch_size);
        
        for (size_t i = 0; i < batch_size; ++i) {
            batch.push_back(std::make_unique<callback_job>([]() -> kcenon::common::VoidResult {
                return kcenon::common::ok();
            }));
        }
        
        auto result = pool->enqueue_batch(std::move(batch));
        benchmark::DoNotOptimize(result);
    }
    
    pool->stop();
    state.SetItemsProcessed(state.iterations() * batch_size);
}
// Workers x Batch size
BENCHMARK(BM_BatchJobSubmission)->Args({4, 10})->Args({4, 100})->Args({4, 1000})
                                ->Args({8, 10})->Args({8, 100})->Args({8, 1000});

// Benchmark scaling efficiency
static void BM_ScalingEfficiency(benchmark::State& state) {
    const size_t num_workers = state.range(0);
    const size_t total_jobs = 10000;
    
    auto pool = create_pool_with_workers(num_workers);
    pool->start();
    
    std::atomic<size_t> jobs_completed{0};
    std::mutex done_mutex;
    std::condition_variable done_cv;
    
    for (auto _ : state) {
        state.PauseTiming();
        jobs_completed.store(0, std::memory_order_relaxed);
        
        // Pre-allocate batch outside timed region without launching work prematurely
        std::vector<std::unique_ptr<job>> batch;
        batch.reserve(total_jobs);
        for (size_t i = 0; i < total_jobs; ++i) {
            batch.push_back(std::make_unique<callback_job>(
                [&jobs_completed, &done_mutex, &done_cv, total_jobs]() -> kcenon::common::VoidResult {
                    // Deterministic register-bound work
                    std::uint64_t acc = 1;
                    for (int j = 0; j < 1000; ++j) {
                        acc = acc * 1664525u + 1013904223u;
                    }
                    benchmark::DoNotOptimize(acc);
                    if (jobs_completed.fetch_add(1, std::memory_order_release) + 1 == total_jobs) {
                        std::lock_guard<std::mutex> lock(done_mutex);
                        done_cv.notify_one();
                    }
                    return kcenon::common::ok();
                }));
        }
        state.ResumeTiming();

        (void)pool->enqueue_batch(std::move(batch));

        // Wait for completion without starving worker threads via yield-spinning
        {
            std::unique_lock<std::mutex> lock(done_mutex);
            done_cv.wait(lock, [&jobs_completed, total_jobs]() {
                return jobs_completed.load(std::memory_order_acquire) >= total_jobs;
            });
        }
    }
    
    pool->stop();
    
    state.SetItemsProcessed(state.iterations() * total_jobs);
    
    // Calculate scaling efficiency compared to single thread
    if (num_workers > 1) {
        state.counters["workers"] = num_workers;
        state.counters["jobs_per_worker"] = total_jobs / num_workers;
    }
}
BENCHMARK(BM_ScalingEfficiency)->Arg(1)->Arg(2)->Arg(4)->Arg(8)->Arg(16);

namespace {

void busy_wait_us(size_t duration_us) {
    if (duration_us == 0) {
        return;
    }
    const auto target = std::chrono::steady_clock::now() + std::chrono::microseconds(duration_us);
    while (std::chrono::steady_clock::now() < target) {
        benchmark::ClobberMemory();
    }
}

void run_e2e_throughput_benchmark(
    benchmark::State& state,
    std::shared_ptr<thread_pool> pool,
    size_t num_producers,
    size_t job_duration_us) {
    const size_t total_jobs =
        (job_duration_us >= 100) ? 200 : ((job_duration_us >= 10) ? 2000 : 10000);

    if (pool->start().is_err()) {
        state.SkipWithError("Failed to start thread_pool");
        return;
    }

    std::atomic<size_t> remaining{0};
    std::mutex done_mutex;
    std::condition_variable done_cv;

    std::mutex start_mutex;
    std::condition_variable start_cv;
    uint64_t generation = 0;
    bool shutdown_producers = false;
    std::vector<std::thread> producers;

    auto make_e2e_job = [&]() {
        return std::make_unique<callback_job>(
            [&remaining, &done_mutex, &done_cv, job_duration_us]() -> kcenon::common::VoidResult {
                busy_wait_us(job_duration_us);
                if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                    std::lock_guard<std::mutex> lock(done_mutex);
                    done_cv.notify_one();
                }
                return kcenon::common::ok();
            });
    };

    if (num_producers > 1) {
        producers.reserve(num_producers);
        const size_t base = total_jobs / num_producers;
        const size_t rem = total_jobs % num_producers;
        for (size_t p = 0; p < num_producers; ++p) {
            const size_t count = base + (p < rem ? 1 : 0);
            producers.emplace_back([&, count]() {
                uint64_t local_gen = 0;
                while (true) {
                    {
                        std::unique_lock<std::mutex> lock(start_mutex);
                        start_cv.wait(lock, [&]() {
                            return shutdown_producers || generation > local_gen;
                        });
                        if (shutdown_producers) {
                            return;
                        }
                        local_gen = generation;
                    }
                    for (size_t i = 0; i < count; ++i) {
                        while (pool->enqueue(make_e2e_job()).is_err()) {
                            std::this_thread::yield();
                        }
                    }
                }
            });
        }
    }

    for (auto _ : state) {
        remaining.store(total_jobs, std::memory_order_release);

        if (num_producers == 1) {
            for (size_t i = 0; i < total_jobs; ++i) {
                while (pool->enqueue(make_e2e_job()).is_err()) {
                    std::this_thread::yield();
                }
            }
        } else {
            std::lock_guard<std::mutex> lock(start_mutex);
            ++generation;
            start_cv.notify_all();
        }

        std::unique_lock<std::mutex> lock(done_mutex);
        done_cv.wait(lock, [&]() { return remaining.load(std::memory_order_acquire) == 0; });
    }

    if (num_producers > 1) {
        {
            std::lock_guard<std::mutex> lock(start_mutex);
            shutdown_producers = true;
            ++generation;
            start_cv.notify_all();
        }
        for (auto& producer : producers) {
            producer.join();
        }
    }

    pool->stop();

    const double processed = static_cast<double>(state.iterations()) * static_cast<double>(total_jobs);
    state.SetItemsProcessed(static_cast<int64_t>(processed));
    state.counters["jobs/sec"] = benchmark::Counter(processed, benchmark::Counter::kIsRate);
}

}  // namespace

// End-to-end throughput benchmark: submits fixed batches from 1/4/8 producer
// threads and awaits full worker completion inside the timed loop.
static void BM_JobThroughputE2E(benchmark::State& state) {
    const size_t num_producers = static_cast<size_t>(state.range(0));
    const size_t num_workers = static_cast<size_t>(state.range(1));
    const size_t job_duration_us = static_cast<size_t>(state.range(2));
    run_e2e_throughput_benchmark(
        state, create_pool_with_workers(num_workers), num_producers, job_duration_us);
}
BENCHMARK(BM_JobThroughputE2E)
    ->Args({1, 4, 0})->Args({1, 4, 1})->Args({1, 4, 10})
    ->Args({1, 8, 0})->Args({1, 8, 1})->Args({1, 8, 10})->Args({1, 8, 100})
    ->Args({4, 4, 0})->Args({4, 8, 0})->Args({4, 8, 1})
    ->Args({8, 8, 0})->Args({8, 8, 1})->Args({8, 8, 10})
    ->UseRealTime();

// Compares central mutex job_queue (0), adaptive performance_first (1),
// adaptive balanced (2), and segmented lockfree_queue_adapter (3) under 4P/8P contention.
static void BM_JobThroughputE2EQueueBackends(benchmark::State& state) {
    const int backend = static_cast<int>(state.range(0));
    const size_t num_producers = static_cast<size_t>(state.range(1));
    const size_t num_workers = static_cast<size_t>(state.range(2));
    const size_t job_duration_us = static_cast<size_t>(state.range(3));

    std::unique_ptr<pool_queue_adapter_interface> adapter;
    switch (backend) {
        case 1:
            adapter = make_adaptive_queue_adapter(adaptive_job_queue::policy::performance_first);
            break;
        case 2:
            adapter = make_adaptive_queue_adapter(adaptive_job_queue::policy::balanced);
            break;
        case 3:
            adapter = make_lockfree_queue_adapter();
            break;
        case 0:
        default:
            break;
    }

    run_e2e_throughput_benchmark(
        state, create_pool_with_workers(num_workers, std::move(adapter)), num_producers, job_duration_us);
}
BENCHMARK(BM_JobThroughputE2EQueueBackends)
    ->Args({0, 4, 4, 0})->Args({1, 4, 4, 0})->Args({2, 4, 4, 0})->Args({3, 4, 4, 0})
    ->Args({0, 8, 4, 0})->Args({1, 8, 4, 0})->Args({2, 8, 4, 0})->Args({3, 8, 4, 0})
    ->Args({0, 4, 8, 0})->Args({1, 4, 8, 0})->Args({2, 4, 8, 0})->Args({3, 4, 8, 0})
    ->Args({0, 8, 8, 0})->Args({1, 8, 8, 0})->Args({2, 8, 8, 0})->Args({3, 8, 8, 0})
    ->Args({0, 8, 8, 1})->Args({1, 8, 8, 1})->Args({2, 8, 8, 1})->Args({3, 8, 8, 1})
    ->UseRealTime();

// Full thread pool lifecycle benchmark: construct + start() + 1 barrier job + stop().
static void BM_ThreadPoolLifecycle(benchmark::State& state) {
    const size_t worker_count = static_cast<size_t>(state.range(0));

    for (auto _ : state) {
        auto pool = create_pool_with_workers(worker_count);
        if (pool->start().is_err()) {
            state.SkipWithError("Failed to start thread_pool");
            break;
        }

        std::mutex done_mutex;
        std::condition_variable done_cv;
        bool done = false;
        auto barrier = std::make_unique<callback_job>(
            [&done_mutex, &done_cv, &done]() -> kcenon::common::VoidResult {
                {
                    std::lock_guard<std::mutex> lock(done_mutex);
                    done = true;
                }
                done_cv.notify_one();
                return kcenon::common::ok();
            });

        if (pool->enqueue(std::move(barrier)).is_err()) {
            pool->stop();
            state.SkipWithError("Failed to enqueue barrier job");
            break;
        }

        {
            std::unique_lock<std::mutex> lock(done_mutex);
            done_cv.wait(lock, [&]() { return done; });
        }

        pool->stop();
        benchmark::DoNotOptimize(pool);
    }

    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_ThreadPoolLifecycle)->Arg(1)->Arg(2)->Arg(4)->Arg(8)->Arg(16)->UseRealTime();

BENCHMARK_MAIN();