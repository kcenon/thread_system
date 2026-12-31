// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file queue_comparison_benchmark.cpp
 * @brief MPMC queue contention comparison against moodycamel::ConcurrentQueue.
 *
 * Benchmarks both zero-alloc pointer cycling and allocation-inclusive enqueue/dequeue
 * across 1, 4, 8, and 16 threads, reporting explicit FIFO ordering semantics.
 */

#include "report_utils.h"

#include <concurrentqueue.h>
#include <kcenon/thread/core/callback_job.h>
#include <kcenon/thread/core/job_queue.h>
#include <kcenon/thread/lockfree/lockfree_job_queue.h>
#include <kcenon/thread/queue/adaptive_job_queue.h>

#include <atomic>
#include <barrier>
#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace kcenon::thread;
using namespace kcenon::thread::bench_report;

namespace {

constexpr std::size_t kInitialJobs = 1024;
constexpr std::size_t kPairsPointerCycling = 50000;
constexpr std::size_t kPairsAllocInclusive = 25000;

struct JobQueueAdapter {
    using queue_type = job_queue;
    static constexpr const char* name = "thread_system::job_queue";
    static constexpr const char* semantics = "Strict FIFO (mutex)";
    static auto make() -> std::shared_ptr<queue_type> { return std::make_shared<queue_type>(); }
    static auto enqueue(queue_type& q, std::unique_ptr<job>&& j) -> bool {
        return q.enqueue(std::move(j)).is_ok();
    }
    static auto try_dequeue(queue_type& q, std::unique_ptr<job>& out) -> bool {
        auto res = q.try_dequeue();
        if (res.is_ok()) {
            out = std::move(res.value());
            return true;
        }
        return false;
    }
};

struct LockfreeQueueAdapter {
    using queue_type = detail::lockfree_job_queue;
    static constexpr const char* name = "detail::lockfree_job_queue";
    static constexpr const char* semantics = "Segment-order MPMC (lock-free)";
    static auto make() -> std::shared_ptr<queue_type> { return std::make_shared<queue_type>(); }
    static auto enqueue(queue_type& q, std::unique_ptr<job>&& j) -> bool {
        return q.enqueue(std::move(j)).is_ok();
    }
    static auto try_dequeue(queue_type& q, std::unique_ptr<job>& out) -> bool {
        auto res = q.try_dequeue();
        if (res.is_ok()) {
            out = std::move(res.value());
            return true;
        }
        return false;
    }
};

struct AdaptiveMutexAdapter {
    using queue_type = adaptive_job_queue;
    static constexpr const char* name = "adaptive_job_queue (accuracy_first)";
    static constexpr const char* semantics = "Strict FIFO (mutex)";
    static auto make() -> std::shared_ptr<queue_type> {
        return std::make_shared<queue_type>(adaptive_job_queue::policy::accuracy_first);
    }
    static auto enqueue(queue_type& q, std::unique_ptr<job>&& j) -> bool {
        return q.enqueue(std::move(j)).is_ok();
    }
    static auto try_dequeue(queue_type& q, std::unique_ptr<job>& out) -> bool {
        auto res = q.try_dequeue();
        if (res.is_ok()) {
            out = std::move(res.value());
            return true;
        }
        return false;
    }
};

struct AdaptiveLockfreeAdapter {
    using queue_type = adaptive_job_queue;
    static constexpr const char* name = "adaptive_job_queue (performance_first)";
    static constexpr const char* semantics = "Segment-order MPMC (lock-free)";
    static auto make() -> std::shared_ptr<queue_type> {
        return std::make_shared<queue_type>(adaptive_job_queue::policy::performance_first);
    }
    static auto enqueue(queue_type& q, std::unique_ptr<job>&& j) -> bool {
        return q.enqueue(std::move(j)).is_ok();
    }
    static auto try_dequeue(queue_type& q, std::unique_ptr<job>& out) -> bool {
        auto res = q.try_dequeue();
        if (res.is_ok()) {
            out = std::move(res.value());
            return true;
        }
        return false;
    }
};

struct MoodycamelAdapter {
    using queue_type = moodycamel::ConcurrentQueue<std::unique_ptr<job>>;
    static constexpr const char* name = "moodycamel::ConcurrentQueue";
    static constexpr const char* semantics = "Per-producer FIFO (lock-free)";
    static auto make() -> std::shared_ptr<queue_type> { return std::make_shared<queue_type>(); }
    static auto enqueue(queue_type& q, std::unique_ptr<job>&& j) -> bool {
        return q.enqueue(std::move(j));
    }
    static auto try_dequeue(queue_type& q, std::unique_ptr<job>& out) -> bool {
        return q.try_dequeue(out);
    }
};

template <typename Adapter>
auto run_queue_benchmark(const CliOptions& opts,
                         std::size_t threads,
                         bool alloc_inclusive) -> BenchmarkRecord {
    const std::size_t pairs_per_thread =
        alloc_inclusive ? kPairsAllocInclusive : kPairsPointerCycling;
    const std::size_t total_pairs = threads * pairs_per_thread;
    const std::string scenario =
        std::string(alloc_inclusive ? "alloc_inclusive_" : "pointer_cycling_") +
        std::to_string(threads) + "T";

    auto measure_once = [&]() -> double {
        auto queue = Adapter::make();
        for (std::size_t i = 0; i < kInitialJobs; ++i) {
            auto filler = std::make_unique<callback_job>(
                []() -> kcenon::common::VoidResult { return kcenon::common::ok(); });
            while (!Adapter::enqueue(*queue, std::move(filler))) {
            }
        }

        std::barrier sync_point(static_cast<std::ptrdiff_t>(threads + 1));
        std::vector<std::thread> workers;
        workers.reserve(threads);

        for (std::size_t t = 0; t < threads; ++t) {
            workers.emplace_back([&, pairs_per_thread, alloc_inclusive]() {
                sync_point.arrive_and_wait();
                for (std::size_t i = 0; i < pairs_per_thread; ++i) {
                    if (alloc_inclusive) {
                        auto fresh = std::make_unique<callback_job>(
                            []() -> kcenon::common::VoidResult { return kcenon::common::ok(); });
                        while (!Adapter::enqueue(*queue, std::move(fresh))) {
                        }
                        std::unique_ptr<job> taken;
                        if (Adapter::try_dequeue(*queue, taken)) {
                            volatile auto* ptr = taken.get();
                            (void)ptr;
                        }
                    } else {
                        std::unique_ptr<job> taken;
                        if (!Adapter::try_dequeue(*queue, taken)) {
                            continue;
                        }
                        while (!Adapter::enqueue(*queue, std::move(taken))) {
                        }
                    }
                }
                sync_point.arrive_and_wait();
            });
        }

        sync_point.arrive_and_wait();
        const auto t0 = std::chrono::steady_clock::now();
        sync_point.arrive_and_wait();
        const auto t1 = std::chrono::steady_clock::now();

        for (auto& w : workers) {
            w.join();
        }
        return static_cast<double>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    };

    // Warmup
    (void)measure_once();

    std::vector<double> samples;
    samples.reserve(opts.repetitions);
    for (std::size_t rep = 0; rep < opts.repetitions; ++rep) {
        samples.push_back(measure_once());
    }

    BenchmarkRecord rec;
    rec.suite = alloc_inclusive ? "queue_alloc_inclusive" : "queue_pointer_cycling";
    rec.scenario = scenario;
    rec.library = Adapter::name;
    rec.semantics = Adapter::semantics;
    rec.producers = threads;
    rec.workers = threads;
    rec.items = total_pairs;
    rec.samples_ns = std::move(samples);
    rec.stats = compute_stats(rec.samples_ns, total_pairs);
    return rec;
}

template <typename Adapter>
void run_all_threads(const CliOptions& opts,
                     std::vector<BenchmarkRecord>& out,
                     bool alloc_inclusive) {
    const std::string mode_prefix = alloc_inclusive ? "alloc_inclusive_" : "pointer_cycling_";
    for (std::size_t threads : {std::size_t{1}, std::size_t{4}, std::size_t{8}, std::size_t{16}}) {
        const std::string scenario = mode_prefix + std::to_string(threads) + "T";
        if (!opts.filter.empty() && scenario.find(opts.filter) == std::string::npos) {
            continue;
        }
        out.push_back(run_queue_benchmark<Adapter>(opts, threads, alloc_inclusive));
    }
}

}  // namespace

int main(int argc, char** argv) {
    const CliOptions opts = parse_cli(argc, argv);
    const HardwareMetadata meta = collect_hardware_metadata(opts.repetitions);
    std::vector<BenchmarkRecord> records;

    for (bool alloc_inclusive : {false, true}) {
        run_all_threads<JobQueueAdapter>(opts, records, alloc_inclusive);
        run_all_threads<LockfreeQueueAdapter>(opts, records, alloc_inclusive);
        run_all_threads<AdaptiveMutexAdapter>(opts, records, alloc_inclusive);
        run_all_threads<AdaptiveLockfreeAdapter>(opts, records, alloc_inclusive);
        run_all_threads<MoodycamelAdapter>(opts, records, alloc_inclusive);
    }

    emit_reports("External Queue Contention Comparison", meta, records, opts, true);
    return 0;
}
