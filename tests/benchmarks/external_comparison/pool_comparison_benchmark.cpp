// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file pool_comparison_benchmark.cpp
 * @brief Same-machine comparison benchmark: thread_system vs oneTBB vs Taskflow vs BS::thread_pool.
 *
 * Workloads:
 *   (a) Coarse tasks (50 us, 100 us, 4/8/16 workers)
 *   (b) Fine-grained dynamic E2E tasks (0 us, 1 us, 1P and 8P producers)
 *   (c) Nested fork-join fan-out (worker-spawned subtasks)
 *   (d) Repeating static DAG execution (dag_scheduler vs Taskflow vs oneTBB::flow)
 */

#include "report_utils.h"

#include <BS_thread_pool.hpp>
#include <kcenon/thread/core/callback_job.h>
#include <kcenon/thread/core/thread_pool.h>
#include <kcenon/thread/core/thread_worker.h>
#include <kcenon/thread/dag/dag_job_builder.h>
#include <kcenon/thread/dag/dag_scheduler.h>
#include <taskflow/taskflow.hpp>
#include <tbb/flow_graph.h>
#include <tbb/task_arena.h>
#include <tbb/task_group.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace kcenon::thread;
using namespace kcenon::thread::bench_report;

namespace {

inline void do_busy_work_us(std::size_t duration_us, std::atomic<std::uint64_t>& sink) {
    if (duration_us == 0) {
        sink.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    const auto target = std::chrono::steady_clock::now() + std::chrono::microseconds(duration_us);
    std::uint64_t acc = 1;
    while (std::chrono::steady_clock::now() < target) {
        acc = acc * 1664525u + 1013904223u;
    }
    sink.fetch_add(acc, std::memory_order_relaxed);
}

auto make_ts_pool(std::size_t workers) -> std::shared_ptr<thread_pool> {
    auto pool = std::make_shared<thread_pool>("ext_cmp_pool");
    std::vector<std::unique_ptr<thread_worker>> worker_vec;
    worker_vec.reserve(workers);
    for (std::size_t i = 0; i < workers; ++i) {
        worker_vec.push_back(std::make_unique<thread_worker>());
    }
    (void)pool->enqueue_batch(std::move(worker_vec));
    (void)pool->start();
    return pool;
}

template <typename Fn>
auto measure_repetitions(const CliOptions& opts,
                         const std::string& suite,
                         const std::string& scenario,
                         const std::string& library,
                         const std::string& semantics,
                         std::size_t producers,
                         std::size_t workers,
                         std::size_t items,
                         Fn&& fn) -> BenchmarkRecord {
    // Warmup iteration
    fn();

    std::vector<double> samples;
    samples.reserve(opts.repetitions);
    for (std::size_t rep = 0; rep < opts.repetitions; ++rep) {
        const auto t0 = std::chrono::steady_clock::now();
        fn();
        const auto t1 = std::chrono::steady_clock::now();
        const double ns = static_cast<double>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
        samples.push_back(ns);
    }

    BenchmarkRecord rec;
    rec.suite = suite;
    rec.scenario = scenario;
    rec.library = library;
    rec.semantics = semantics;
    rec.producers = producers;
    rec.workers = workers;
    rec.items = items;
    rec.samples_ns = std::move(samples);
    rec.stats = compute_stats(rec.samples_ns, items);
    return rec;
}

void run_dynamic_e2e(const CliOptions& opts,
                     std::vector<BenchmarkRecord>& out,
                     const std::string& suite,
                     const std::string& scenario,
                     std::size_t producers,
                     std::size_t workers,
                     std::size_t tasks,
                     std::size_t work_us) {
    if (!opts.filter.empty() && scenario.find(opts.filter) == std::string::npos) {
        return;
    }

    std::atomic<std::uint64_t> sink{0};

    // Helper for multi-producer barrier synchronization outside timed section
    auto run_with_producers = [&](auto&& submit_one) {
        std::atomic<std::size_t> remaining{tasks};
        std::mutex done_mutex;
        std::condition_variable done_cv;

        auto complete_task = [&]() {
            do_busy_work_us(work_us, sink);
            if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                std::lock_guard<std::mutex> lock(done_mutex);
                done_cv.notify_one();
            }
        };

        if (producers == 1) {
            for (std::size_t i = 0; i < tasks; ++i) {
                submit_one(complete_task);
            }
        } else {
            std::vector<std::thread> threads;
            threads.reserve(producers);
            const std::size_t base = tasks / producers;
            const std::size_t rem = tasks % producers;
            for (std::size_t p = 0; p < producers; ++p) {
                const std::size_t count = base + (p < rem ? 1 : 0);
                threads.emplace_back([&, count]() {
                    for (std::size_t i = 0; i < count; ++i) {
                        submit_one(complete_task);
                    }
                });
            }
            for (auto& t : threads) {
                t.join();
            }
        }

        std::unique_lock<std::mutex> lock(done_mutex);
        done_cv.wait(lock, [&]() { return remaining.load(std::memory_order_acquire) == 0; });
    };

    // 1. thread_system
    {
        auto pool = make_ts_pool(workers);
        out.push_back(measure_repetitions(
            opts, suite, scenario, "thread_system", "mutex job_queue", producers, workers, tasks,
            [&]() {
                run_with_producers([&](const auto& cb) {
                    auto job = std::make_unique<callback_job>(
                        [&cb]() -> kcenon::common::VoidResult {
                            cb();
                            return kcenon::common::ok();
                        });
                    while (pool->enqueue(std::move(job)).is_err()) {
                        std::this_thread::yield();
                    }
                });
            }));
        (void)pool->stop();
    }

    // 2. oneTBB
    {
        tbb::task_arena arena(static_cast<int>(workers));
        out.push_back(measure_repetitions(
            opts, suite, scenario, "oneTBB", "task_arena + task_group", producers, workers, tasks,
            [&]() {
                arena.execute([&]() {
                    tbb::task_group tg;
                    if (producers == 1) {
                        for (std::size_t i = 0; i < tasks; ++i) {
                            tg.run([&, work_us]() { do_busy_work_us(work_us, sink); });
                        }
                    } else {
                        std::vector<std::thread> threads;
                        threads.reserve(producers);
                        const std::size_t base = tasks / producers;
                        const std::size_t rem = tasks % producers;
                        for (std::size_t p = 0; p < producers; ++p) {
                            const std::size_t count = base + (p < rem ? 1 : 0);
                            threads.emplace_back([&, count, work_us]() {
                                for (std::size_t i = 0; i < count; ++i) {
                                    tg.run([&, work_us]() { do_busy_work_us(work_us, sink); });
                                }
                            });
                        }
                        for (auto& t : threads) {
                            t.join();
                        }
                    }
                    tg.wait();
                });
            }));
    }

    // 3. Taskflow
    {
        tf::Executor executor(workers);
        out.push_back(measure_repetitions(
            opts, suite, scenario, "Taskflow", "tf::Executor async", producers, workers, tasks,
            [&]() {
                run_with_producers([&](const auto& cb) {
                    executor.silent_async(cb);
                });
            }));
        executor.wait_for_all();
    }

    // 4. BS::thread_pool
    {
        BS::thread_pool<> bs_pool(workers);
        out.push_back(measure_repetitions(
            opts, suite, scenario, "BS::thread_pool", "detach_task + wait", producers, workers, tasks,
            [&]() {
                run_with_producers([&](const auto& cb) {
                    bs_pool.detach_task(cb);
                });
            }));
        bs_pool.wait();
    }
}

void run_nested_fork_join(const CliOptions& opts,
                          std::vector<BenchmarkRecord>& out,
                          std::size_t workers) {
    constexpr std::size_t kParents = 64;
    constexpr std::size_t kChildrenPerParent = 64;
    constexpr std::size_t kTotalLeaves = kParents * kChildrenPerParent;
    constexpr std::size_t kLeafWorkUs = 1;
    const std::string scenario = "nested_fork_join_64x64_1us";

    if (!opts.filter.empty() && scenario.find(opts.filter) == std::string::npos) {
        return;
    }

    std::atomic<std::uint64_t> sink{0};

    // 1. thread_system
    {
        auto pool = make_ts_pool(workers);
        out.push_back(measure_repetitions(
            opts, "nested_fork_join", scenario, "thread_system", "nested enqueue", 1, workers,
            kTotalLeaves, [&]() {
                std::atomic<std::size_t> remaining{kTotalLeaves};
                std::mutex m;
                std::condition_variable cv;
                for (std::size_t p = 0; p < kParents; ++p) {
                    (void)pool->enqueue(std::make_unique<callback_job>(
                        [&pool, &remaining, &m, &cv, &sink]() -> kcenon::common::VoidResult {
                            for (std::size_t c = 0; c < kChildrenPerParent; ++c) {
                                (void)pool->enqueue(std::make_unique<callback_job>(
                                    [&remaining, &m, &cv, &sink]() -> kcenon::common::VoidResult {
                                        do_busy_work_us(kLeafWorkUs, sink);
                                        if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                                            std::lock_guard<std::mutex> lock(m);
                                            cv.notify_one();
                                        }
                                        return kcenon::common::ok();
                                    }));
                            }
                            return kcenon::common::ok();
                        }));
                }
                std::unique_lock<std::mutex> lock(m);
                cv.wait(lock, [&]() { return remaining.load(std::memory_order_acquire) == 0; });
            }));
        (void)pool->stop();
    }

    // 2. oneTBB
    {
        tbb::task_arena arena(static_cast<int>(workers));
        out.push_back(measure_repetitions(
            opts, "nested_fork_join", scenario, "oneTBB", "nested task_group", 1, workers,
            kTotalLeaves, [&]() {
                arena.execute([&]() {
                    tbb::task_group tg;
                    for (std::size_t p = 0; p < kParents; ++p) {
                        tg.run([&sink]() {
                            tbb::task_group inner;
                            for (std::size_t c = 0; c < kChildrenPerParent; ++c) {
                                inner.run([&sink]() { do_busy_work_us(kLeafWorkUs, sink); });
                            }
                            inner.wait();
                        });
                    }
                    tg.wait();
                });
            }));
    }

    // 3. Taskflow
    {
        tf::Executor executor(workers);
        out.push_back(measure_repetitions(
            opts, "nested_fork_join", scenario, "Taskflow", "nested silent_async", 1, workers,
            kTotalLeaves, [&]() {
                std::atomic<std::size_t> remaining{kTotalLeaves};
                std::mutex m;
                std::condition_variable cv;
                for (std::size_t p = 0; p < kParents; ++p) {
                    executor.silent_async([&]() {
                        for (std::size_t c = 0; c < kChildrenPerParent; ++c) {
                            executor.silent_async([&]() {
                                do_busy_work_us(kLeafWorkUs, sink);
                                if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                                    std::lock_guard<std::mutex> lock(m);
                                    cv.notify_one();
                                }
                            });
                        }
                    });
                }
                std::unique_lock<std::mutex> lock(m);
                cv.wait(lock, [&]() { return remaining.load(std::memory_order_acquire) == 0; });
            }));
        executor.wait_for_all();
    }

    // 4. BS::thread_pool
    {
        BS::thread_pool<> bs_pool(workers);
        out.push_back(measure_repetitions(
            opts, "nested_fork_join", scenario, "BS::thread_pool", "nested detach_task", 1, workers,
            kTotalLeaves, [&]() {
                std::atomic<std::size_t> remaining{kTotalLeaves};
                std::mutex m;
                std::condition_variable cv;
                for (std::size_t p = 0; p < kParents; ++p) {
                    bs_pool.detach_task([&]() {
                        for (std::size_t c = 0; c < kChildrenPerParent; ++c) {
                            bs_pool.detach_task([&]() {
                                do_busy_work_us(kLeafWorkUs, sink);
                                if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                                    std::lock_guard<std::mutex> lock(m);
                                    cv.notify_one();
                                }
                            });
                        }
                    });
                }
                std::unique_lock<std::mutex> lock(m);
                cv.wait(lock, [&]() { return remaining.load(std::memory_order_acquire) == 0; });
            }));
        bs_pool.wait();
    }
}

void run_static_dag_comparison(const CliOptions& opts,
                               std::vector<BenchmarkRecord>& out,
                               std::size_t workers) {
    constexpr std::size_t kStages = 16;
    constexpr std::size_t kBranches = 4;
    constexpr std::size_t kGraphRuns = 20;
    // Nodes per graph: 1 + kStages * kBranches + 1 (fan-out -> branches -> barrier per stage)
    // Wait: simpler diamond chain: kStages diamonds of (1 root -> kBranches leaves -> 1 join)
    constexpr std::size_t kNodesPerRun = kStages * (1 + kBranches) + 1;
    constexpr std::size_t kTotalNodes = kNodesPerRun * kGraphRuns;
    const std::string scenario = "static_dag_16stage_4branch_x20";

    if (!opts.filter.empty() && scenario.find(opts.filter) == std::string::npos) {
        return;
    }

    std::atomic<std::uint64_t> sink{0};

    // 1. thread_system::dag_scheduler (requires reset()+rebuild per graph run)
    {
        auto pool = make_ts_pool(workers);
        dag_scheduler scheduler(pool);
        out.push_back(measure_repetitions(
            opts, "static_dag", scenario, "thread_system", "dag_scheduler (reset+rebuild)", 1,
            workers, kTotalNodes, [&]() {
                for (std::size_t run = 0; run < kGraphRuns; ++run) {
                    (void)scheduler.reset();
                    job_id prev_join = INVALID_JOB_ID;
                    for (std::size_t s = 0; s < kStages; ++s) {
                        dag_job_builder split_builder("split");
                        split_builder.work([&sink]() -> kcenon::common::VoidResult {
                            sink.fetch_add(1, std::memory_order_relaxed);
                            return kcenon::common::ok();
                        });
                        if (prev_join != INVALID_JOB_ID) {
                            split_builder.depends_on(prev_join);
                        }
                        const auto split_id = scheduler.add_job(std::move(split_builder));

                        std::vector<job_id> branch_ids;
                        branch_ids.reserve(kBranches);
                        for (std::size_t b = 0; b < kBranches; ++b) {
                            dag_job_builder branch_builder("branch");
                            branch_builder.depends_on(split_id).work(
                                [&sink]() -> kcenon::common::VoidResult {
                                    sink.fetch_add(1, std::memory_order_relaxed);
                                    return kcenon::common::ok();
                                });
                            branch_ids.push_back(scheduler.add_job(std::move(branch_builder)));
                        }

                        if (s + 1 == kStages) {
                            dag_job_builder join_builder("final_join");
                            join_builder.depends_on(branch_ids).work(
                                [&sink]() -> kcenon::common::VoidResult {
                                    sink.fetch_add(1, std::memory_order_relaxed);
                                    return kcenon::common::ok();
                                });
                            (void)scheduler.add_job(std::move(join_builder));
                        } else {
                            dag_job_builder next_join("join");
                            next_join.depends_on(branch_ids).work(
                                [&sink]() -> kcenon::common::VoidResult {
                                    sink.fetch_add(1, std::memory_order_relaxed);
                                    return kcenon::common::ok();
                                });
                            prev_join = scheduler.add_job(std::move(next_join));
                        }
                    }
                    auto fut = scheduler.execute_all();
                    (void)fut.get();
                }
            }));
        (void)pool->stop();
    }

    // 2. Taskflow (static graph built once, executed kGraphRuns times)
    {
        tf::Executor executor(workers);
        tf::Taskflow taskflow;
        tf::Task prev_join;
        for (std::size_t s = 0; s < kStages; ++s) {
            auto split = taskflow.emplace([&sink]() {
                sink.fetch_add(1, std::memory_order_relaxed);
            });
            if (s > 0) {
                prev_join.precede(split);
            }
            auto join = taskflow.emplace([&sink]() {
                sink.fetch_add(1, std::memory_order_relaxed);
            });
            for (std::size_t b = 0; b < kBranches; ++b) {
                auto branch = taskflow.emplace([&sink]() {
                    sink.fetch_add(1, std::memory_order_relaxed);
                });
                split.precede(branch);
                branch.precede(join);
            }
            prev_join = join;
        }

        out.push_back(measure_repetitions(
            opts, "static_dag", scenario, "Taskflow", "reused tf::Taskflow", 1, workers,
            kTotalNodes, [&]() {
                for (std::size_t run = 0; run < kGraphRuns; ++run) {
                    executor.run(taskflow).wait();
                }
            }));
    }

    // 3. oneTBB flow::graph (built once, executed kGraphRuns times)
    {
        tbb::task_arena arena(static_cast<int>(workers));
        tbb::flow::graph g;
        using msg_t = tbb::flow::continue_msg;
        using node_t = tbb::flow::continue_node<msg_t>;

        std::vector<std::unique_ptr<node_t>> nodes;
        nodes.reserve(kStages * (2 + kBranches));
        node_t* prev_join = nullptr;

        for (std::size_t s = 0; s < kStages; ++s) {
            nodes.push_back(std::make_unique<node_t>(g, [&sink](const msg_t&) {
                sink.fetch_add(1, std::memory_order_relaxed);
                return msg_t{};
            }));
            node_t* split = nodes.back().get();
            if (prev_join != nullptr) {
                tbb::flow::make_edge(*prev_join, *split);
            }

            nodes.push_back(std::make_unique<node_t>(g, [&sink](const msg_t&) {
                sink.fetch_add(1, std::memory_order_relaxed);
                return msg_t{};
            }));
            node_t* join = nodes.back().get();

            for (std::size_t b = 0; b < kBranches; ++b) {
                nodes.push_back(std::make_unique<node_t>(g, [&sink](const msg_t&) {
                    sink.fetch_add(1, std::memory_order_relaxed);
                    return msg_t{};
                }));
                node_t* branch = nodes.back().get();
                tbb::flow::make_edge(*split, *branch);
                tbb::flow::make_edge(*branch, *join);
            }
            prev_join = join;
        }

        node_t* entry_node = nodes.front().get();
        out.push_back(measure_repetitions(
            opts, "static_dag", scenario, "oneTBB", "reused flow::graph", 1, workers,
            kTotalNodes, [&]() {
                arena.execute([&]() {
                    for (std::size_t run = 0; run < kGraphRuns; ++run) {
                        entry_node->try_put(msg_t{});
                        g.wait_for_all();
                    }
                });
            }));
    }
}

}  // namespace

int main(int argc, char** argv) {
    const CliOptions opts = parse_cli(argc, argv);
    const HardwareMetadata meta = collect_hardware_metadata(opts.repetitions);
    std::vector<BenchmarkRecord> records;

    // (a) Coarse tasks (50 us, 100 us, 4/8/16 workers)
    for (std::size_t workers : {std::size_t{4}, std::size_t{8}, std::size_t{16}}) {
        run_dynamic_e2e(opts, records, "coarse_tasks",
                        "coarse_50us_1000tasks_" + std::to_string(workers) + "w",
                        1, workers, 1000, 50);
        run_dynamic_e2e(opts, records, "coarse_tasks",
                        "coarse_100us_500tasks_" + std::to_string(workers) + "w",
                        1, workers, 500, 100);
    }

    // (b) Fine-grained dynamic E2E tasks (0 us, 1 us, 1P and 8P producers, 8 workers)
    run_dynamic_e2e(opts, records, "fine_grained_e2e", "fine_0us_10k_1P_8W", 1, 8, 10000, 0);
    run_dynamic_e2e(opts, records, "fine_grained_e2e", "fine_0us_10k_8P_8W", 8, 8, 10000, 0);
    run_dynamic_e2e(opts, records, "fine_grained_e2e", "fine_1us_4k_1P_8W", 1, 8, 4000, 1);
    run_dynamic_e2e(opts, records, "fine_grained_e2e", "fine_1us_4k_8P_8W", 8, 8, 4000, 1);

    // (c) Nested fork-join fan-out
    run_nested_fork_join(opts, records, 8);

    // (d) Repeating static DAG execution
    run_static_dag_comparison(opts, records, 8);

    emit_reports("External Thread Pool Comparison", meta, records, opts, false);
    return 0;
}
