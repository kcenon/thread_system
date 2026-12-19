// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file gbench_thread_pool.cpp
 * @brief Google Benchmark tests for thread pool
 */

#include <benchmark/benchmark.h>
#include <kcenon/common/patterns/result.h>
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
#include <vector>

using namespace kcenon::thread;

// Helper function to create thread pool with workers
static std::shared_ptr<thread_pool> create_pool_with_workers(size_t worker_count) {
    auto pool = std::make_shared<thread_pool>("benchmark_pool");
    
    std::vector<std::unique_ptr<thread_worker>> workers;
    workers.reserve(worker_count);
    for (size_t i = 0; i < worker_count; ++i) {
        workers.push_back(std::make_unique<thread_worker>());
    }
    
    pool->enqueue_batch(std::move(workers));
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

BENCHMARK_MAIN();