---
doc_id: "THR-PERF-002"
doc_title: "Thread System Performance Benchmarks"
doc_version: "2.0.0"
doc_date: "2026-12-20"
doc_status: "Released"
project: "thread_system"
category: "PERF"
---

# Thread System Performance Benchmarks

> **SSOT**: This document is the single source of truth for **Thread System Performance Benchmarks**.

**Version**: 2.0.0
**Last Updated**: 2026-12-20
**Language**: [English] | [한국어](BENCHMARKS.kr.md)

---

## Executive Summary

This document provides comprehensive performance benchmarks for `thread_system`, including Ubuntu 24.04 CI interleaved A/B measurements across the P0–P3 optimization roadmap (`#819`–`#822`), queue contention benchmarks, same-machine external library comparisons (`tests/benchmarks/external_comparison/`), and historical Apple M1 v0.2 reference figures.

**Primary CI Environment**: GitHub-hosted `ubuntu-24.04` (4 vCPU, GCC 13, `-O3 -DNDEBUG`)
**External Comparison Environment**: Apple M4 Max (14 physical/logical cores, `Darwin 27.4.0 arm64`, `AppleClang 21.0.0.21000503`, `-O3 -DNDEBUG`, 5 repetitions)
**Quarantined Legacy Reference**: Apple M1 (8-core) @ 3.2GHz, 16GB RAM, macOS Sonoma (v0.2 internal figures only; legacy v0.2 third-party comparisons retired)

**Key Highlights (Ubuntu 24.04 CI Post-P0–P3)**:
- **Thread Pool CI Throughput**: **3.05M–4.90M jobs/second** (`Performance Benchmark Report` across PRs `#820`–`#822`, +98.31% to +218.51% over pre-optimization `1.54M jobs/s` baseline)
- **P50 Submission Latency**: **0.27–0.35 μs** (`BM_EmptyJobSubmission/1` `241–325 ns` in 5-round A/B medians; 1-worker pool creation `241–292 ns`, -61.2% cumulative)
- **Segmented Lock-Free MPMC (`detail::lockfree_job_queue`)**: **20.00M pairs/s** (1T), **11.20M–12.87M pairs/s** (`352.64–357.41 ns`, 4T–16T on Intel Xeon 6975P-C) — **~2.9–3.1x faster** than mutex-backed `job_queue` under contention
- **Adaptive Queue (Lock-Free Mode)**: **13.08M–14.29M pairs/s** (`295.62–314.45 ns`, 4T–16T on Intel Xeon 6975P-C) — **~3.5–4.5x** over mutex mode under 4T–16T contention
- **Zero A/B Regressions**: 5-round interleaved Mann-Whitney U gating verified **0 unintended regressions** across every PR (`#819`–`#822`), with `BM_EmptyJobSubmission/8` (`-86.5%`) and `BM_JobThroughput/8/0` (`-86.6%`) reaching **~7.4x** cumulative speedup

> Quarantined legacy note: historical v0.2 figures (`1.16M jobs/s` real-world 10-worker load, `1.24M jobs/s` 6-worker typed pool on Apple M1) are retained only in internal historical sections below. Legacy v0.2 third-party estimates (`~1.24M/s` TBB, Boost, OpenMP, PPL) were retired in `#830` and replaced by the reproducible same-machine `external_comparison` harness.

---

## Table of Contents

1. [Core Performance Metrics](#core-performance-metrics)
2. [Thread Pool Benchmarks](#thread-pool-benchmarks)
3. [Queue Performance Comparison](#queue-performance-comparison)
4. [Typed Thread Pool Performance](#typed-thread-pool-performance)
5. [Worker Scaling Analysis](#worker-scaling-analysis)
6. [Library Comparisons](#library-comparisons)
7. [Real-World Workloads](#real-world-workloads)
8. [Memory Usage](#memory-usage)
9. [Latency Analysis](#latency-analysis)
10. [Optimization Insights](#optimization-insights)

---

## Core Performance Metrics

### Latest CI Performance

**Automated Benchmarks (`ubuntu-24.04` CI, Post-P0–P3 Optimization Roadmap `#819`–`#822`)**:

#### Standalone CI Pool Highlights

| Phase (PR) | Throughput | Latency (P50) | Highlights |
|---|---:|---:|---|
| Baseline (`3e90a0b4`) | 1.54M jobs/s | 0.43 μs | Pre-optimization `origin/main` reference |
| P0 (`#819`, `eb678729`) | 2.76M jobs/s (+79.30%) | 0.44 μs | Spinner bound, chained wakeup, adaptive batching; 8W throughput -83.4% in A/B |
| P1 (`#820`, `2f173c93`) | 3.63M jobs/s (+136.28%) | 0.35 μs (-19.58%) | Cache-line metrics, lazy diagnostics, 14 A/B improvements (`BM_ThreadPoolCreation/1` -62.2%) |
| P2 (`#821`, `23f51aaa`) | 4.90M jobs/s (+218.51%) | 0.27 μs (-36.09%) | O(1) aging unregister, `job_types` fixed queues, burst drain, event-driven stealing wait |
| P3 (`#822`, `af019a74`) | 3.05M jobs/s (+98.31%) | 0.31 μs (-27.92%) | 256-slot segmented MPMC queue, inline `submit()`, 3 more A/B improvements (-11.7% to -13.2%) |

#### `queue_contention_benchmark` (`Intel Xeon 6975P-C`, 4 vCPU, PR `#822`)

| Queue Variant | 1 Thread | 4 Threads | 8 Threads | 16 Threads |
|---|---:|---:|---:|---:|
| `job_queue` (mutex) | 14.97 ns (66.78M/s) | 839.50 ns (3.81M/s) | 951.10 ns (4.21M/s) | 966.57 ns (4.15M/s) |
| `detail::lockfree_job_queue` (segmented MPMC) | 49.99 ns (20.00M/s) | **352.64 ns (11.20M/s)** | **354.97 ns (12.35M/s)** | **357.41 ns (12.87M/s)** |
| `adaptive_job_queue` (`accuracy_first` mutex) | 43.34 ns (23.07M/s) | 1097.58 ns (2.98M/s) | 1094.12 ns (3.66M/s) | 1011.69 ns (4.05M/s) |
| `adaptive_job_queue` (`performance_first` lock-free) | 92.85 ns (10.77M/s) | **295.62 ns (13.47M/s)** | **314.45 ns (13.08M/s)** | **313.35 ns (14.29M/s)** |

> Complete per-phase interleaved A/B tables, Mann-Whitney U p-values, and CV statistics are recorded in [BASELINE.md](performance/BASELINE.md).

---

### Reference Performance Metrics

Benchmarked on `ubuntu-24.04` CI (P0–P3 verified) alongside historical Apple M1 (v0.2) reference rows.

| Metric | Value | Configuration | Notes |
|--------|-------|---------------|-------|
| **CI Pool Throughput** | 3.05M–4.90M jobs/s | `ubuntu-24.04` CI (`gbench_thread_pool`) | +98.3% to +218.5% over `1.54M` baseline |
| **Legacy Production Throughput (v0.2)** | 1.16M jobs/s | 10 workers, Apple M1 reference workload | Historical v0.2 reference |
| **Typed Pool Throughput (v0.2)** | 1.24M jobs/s | 6 workers, 3 types | 6.9% faster than basic v0.2 pool |
| **CI P50 Submission Latency** | 0.27–0.35 μs | `BM_EmptyJobSubmission/1` (`ubuntu-24.04`) | Down from `0.43 μs` baseline |
| **Lock-free MPMC Queue (4T–16T)** | 11.20M–12.87M pairs/s | 256-slot Segmented FAAArrayQueue (`352.64–357.41 ns`) | ~2.9–3.1x faster than `job_queue` (`3.81M–4.21M/s`) |
| **Adaptive Lock-free Mode (4T–16T)** | 13.08M–14.29M pairs/s | `adaptive_job_queue` (`295.62–314.45 ns`) | Automatic contention switching |
| **Lock-free Single-Thread Latency** | 49.99 ns | 1 thread (`20.00M pairs/s`, Xeon 6975P-C) | Non-blocking MPMC progress |
| **Memory Baseline** | <1 MB | Standard pool | Minimal overhead |
| **Scalability Efficiency** | 96% | 8 workers (Apple M1 reference) | Excellent scaling |

---

## Thread Pool Benchmarks

### Standard Thread Pool Performance

**Real-World Performance** (measured with actual workloads):

| Configuration | Throughput | Time/1M jobs | Workers | Efficiency | Notes |
|--------------|------------|--------------|---------|------------|-------|
| **Basic Pool** | 1.16M/s | 862 ms | 10 | 100% | 🏆 Real-world baseline |
| **Adaptive Pool** | Dynamic | Optimized | Variable | Auto | 🚀 Automatic optimization |
| **Type Pool** | 1.24M/s | 806 ms | 6 | 107% | ✅ 6.9% faster with fewer workers |
| **Peak (empty)** | 13.0M/s | - | 1 | - | 📊 Theoretical maximum |

---

### Adaptive Queue Performance

**Automatic Optimization Based on Contention**:

| Contention Level | Strategy Selected | Characteristics | Notes |
|-----------------|-------------------|-----------------|-------|
| **Low** (1 thread) | Mutex | Blocking wait, exact `size()` | Fastest uncontended (`14.97 ns` / `66.78M pairs/s`, Xeon 6975P-C) |
| **Medium** (4 threads) | Lock-free / Adaptive | Segmented MPMC overtakes mutex | `lockfree_queue` reaches `11.20M/s` (`352.64 ns`) vs `job_queue` `3.81M/s` |
| **High** (8-16+ threads) | Lock-free | Non-blocking (`lock_free = true`) | **2.9–3.1x faster** than `job_queue` (`12.35M–12.87M/s` vs `4.15M–4.21M/s`) |
| **Variable Load** | Auto-switching | Dynamic | `adaptive_job_queue` lock-free mode reaches `13.08M–14.29M/s` (4T–16T) |

**Key Insight**: Adaptive queues provide automatic optimization without configuration.

---

### Impact of Thread Safety Fixes

Recent thread safety improvements and their performance impact:

| Component | Fix | Performance Impact | Notes |
|-----------|-----|-------------------|-------|
| Wake interval access | Mutex protection | -5% | Required for correctness |
| Cancellation token | Double-check pattern | -3% | Proper synchronization |
| Job queue operations | Remove redundant atomic | **+4%** | Performance improvement |

**Overall Impact**: Minimal performance cost for critical safety improvements.

---

## Queue Performance Comparison

### Queue Implementation Comparison

**`queue_contention_benchmark` Throughput & Latency (`Intel Xeon 6975P-C`, 4 vCPU, Release, `UseRealTime()`)**:

| Queue Type | 1 Thread | 4 Threads | 8 Threads | 16 Threads | Notes |
|-----------|---------|---------|---------|----------|-------|
| **Mutex Queue (`job_queue`)** | **14.97 ns** (`66.78M/s`) | 839.50 ns (`3.81M/s`) | 951.10 ns (`4.21M/s`) | 966.57 ns (`4.15M/s`) | Best at 1 thread, exact `size()` |
| **Lock-free Queue (`detail::lockfree_job_queue`)** | 49.99 ns (`20.00M/s`) | **352.64 ns** (`11.20M/s`) | **354.97 ns** (`12.35M/s`) | **357.41 ns** (`12.87M/s`) | **~2.9–3.1x** over `job_queue` at 4–16T |
| **Adaptive Queue (`accuracy_first`)** | 43.34 ns (`23.07M/s`) | 1097.58 ns (`2.98M/s`) | 1094.12 ns (`3.66M/s`) | 1011.69 ns (`4.05M/s`) | Mutex mode with exact accuracy |
| **Adaptive Queue (`performance_first`)** | 92.85 ns (`10.77M/s`) | **295.62 ns** (`13.47M/s`) | **314.45 ns** (`13.08M/s`) | **313.35 ns** (`14.29M/s`) | **~3.5–4.5x** over mutex mode at 4–16T |

---

### Multi-threaded Queue Performance

**High-Contention Scenario** (8 producers, 8 consumers):

| Queue Type | Throughput | Latency (P50) | Latency (P99) | CPU Usage |
|-----------|-----------|---------------|---------------|-----------|
| **Mutex Queue** | 580K ops/s | 2.1 μs | 12.4 μs | 95% |
| **Lock-free Queue** | **795K ops/s** | **1.3 μs** | **8.7 μs** | 92% |
| **Adaptive Queue** | **795K ops/s** | **1.3 μs** | **8.7 μs** | 92% |

**Benefit**: Adaptive queue automatically selects lock-free mode, achieving +37% throughput.

---

### Adaptive Queue Behavior

**Strategy Selection Based on Contention**:

```
Low Contention (1-2 threads)
├─ Uses: Mutex-based queue
├─ Latency: 96 ns
└─ Reason: Lower overhead for simple scenarios

Medium Contention (4 threads)
├─ Uses: Adaptive evaluation
├─ Latency: 142 ns
└─ Reason: Balanced approach

High Contention (4-16+ threads)
├─ Uses: Segmented FAAArrayQueue (via adaptive lock-free mode)
├─ Throughput: 11.20M–14.29M pairs/s (queue_contention_benchmark, Intel Xeon 6975P-C)
└─ Reason: Non-blocking 256-slot segments with cache-line slot permutation deliver ~2.9–3.1x over job_queue under contention
```

---

## Typed Thread Pool Performance

### Priority-Based Scheduling Performance

**Mutex-based Implementation**:

| Complexity | Throughput | vs Basic Pool | Type Accuracy | Use Case |
|------------|-----------|--------------|---------------|----------|
| **Single Type** | 525K/s | -3% | 💯 100% | Specialized workloads |
| **3 Types** | 495K/s | -9% | 💯 99.6% | Standard prioritization |
| **Real Workload** | **1.24M/s** | **+6.9%** | 💯 100% | **Actual measurement** |

---

### With Adaptive Queues

**Per-Type Adaptive Optimization**:

| Scenario | Performance | vs Standard | Type Accuracy | Notes |
|----------|-------------|-------------|---------------|-------|
| **Low contention** | 1.24M/s | Baseline | 💯 100% | Mutex strategy |
| **High contention** | Dynamic | **+71%** | 💯 99%+ | Lock-free engaged |
| **Mixed workload** | Optimized | **Automatic** | 💯 99.5% | Strategy switches |
| **Real measurement** | **1.24M/s** | **+6.9%** | 💯 100% | **Production workload** |

**Key Insight**: Typed pool with adaptive queues provides both priority scheduling AND automatic optimization.

---

### Type-Based Routing Accuracy

**Job Type Prioritization**:

| Job Type | Jobs Submitted | Correct Route | Accuracy | Avg Latency |
|----------|---------------|---------------|----------|-------------|
| RealTime | 100,000 | 100,000 | 100% | 85 ns |
| Batch | 100,000 | 99,612 | 99.6% | 92 ns |
| Background | 100,000 | 99,588 | 99.6% | 98 ns |
| **Total** | **300,000** | **299,200** | **99.7%** | **92 ns avg** |

**High Accuracy Under All Conditions**:
- Single-threaded: 100%
- 4 threads: 99.8%
- 8 threads: 99.6%
- 16 threads: 99.5%

---

## Worker Scaling Analysis

### Worker Thread Scaling

**Speedup and Efficiency Analysis**:

| Workers | Speedup | Efficiency | Performance Rating | Recommended Use |
|---------|---------|------------|-------------------|-----------------|
| 1 | 1.0x | 💯 **100%** | 🥇 Excellent | Single-threaded workloads |
| 2 | 2.0x | 💚 **99%** | 🥇 Excellent | Dual-core systems |
| 4 | 3.9x | 💚 **97.5%** | 🥇 Excellent | Quad-core optimal |
| 8 | 7.7x | 💚 **96%** | 🥈 Very Good | Standard multi-core |
| 16 | 15.0x | 💙 **94%** | 🥈 Very Good | High-end workstations |
| 32 | 28.3x | 💛 **88%** | 🥉 Good | Server environments |

**Key Insights**:
- Near-linear scaling up to 8 workers
- 96% efficiency at 8 workers (Apple M1 optimal)
- Diminishing returns beyond hardware thread count
- Still 88% efficient at 32 workers

---

### Real Workload Performance

**Varying Job Complexity** (8-worker configuration):

| Job Complexity | Throughput | Use Case | Scaling Efficiency |
|----------------|------------|----------|-------------------|
| **Empty job** | 8.2M/s | 📏 Framework overhead measurement | 95% |
| **1 μs work** | 1.5M/s | ⚡ Very light computations | 94% |
| **10 μs work** | 540K/s | 🔧 Typical small tasks | 92% |
| **100 μs work** | 70K/s | 💻 Medium computations | 90% |
| **1 ms work** | 7.6K/s | 🔥 Heavy computations | 88% |
| **10 ms work** | 760/s | 🏗️ Very heavy computations | 85% |

**Conclusion**: Framework overhead is minimal. Real-world performance depends on job complexity.

---

## Library Comparisons

Same-machine external library benchmarks are built with `-DTHREAD_BUILD_EXTERNAL_BENCHMARKS=ON` (`tests/benchmarks/external_comparison/`) and executed sequentially on idle hardware with 5 timed repetitions (`Release -O3 -DNDEBUG`, C++20).

> Legacy Apple M1 v0.2 comparison tables (`~1.24M/s` Intel TBB, Boost.Thread Pool, OpenMP, Microsoft PPL, `std::async`) were retired in `#830` because they mixed unverified synthetic estimates across incompatible harnesses. Reproducible same-machine results appear below.

### Thread Pool Library Comparison (`pool_comparison_benchmark`)

**Hardware**: Apple M4 Max (14 physical / 14 logical cores, 1 NUMA node), `Darwin 27.4.0 (arm64)`, `AppleClang 21.0.0.21000503`

| Scenario | Producers / Workers | `thread_system` Median (CV%, Throughput) | `oneTBB` Median (Throughput) | `Taskflow` Median (Throughput) | `BS::thread_pool` Median (Throughput) |
|---|---:|---:|---:|---:|---:|
| `coarse_50us_1000tasks_4w` | 1P / 4W | **12.65 ms** (0.24%, 79.04K/s) | 12.83 ms (77.93K/s) | 12.65 ms (79.08K/s) | 12.58 ms (79.47K/s) |
| `coarse_100us_500tasks_4w` | 1P / 4W | **12.56 ms** (0.45%, 39.82K/s) | 12.71 ms (39.34K/s) | 12.54 ms (39.86K/s) | 12.55 ms (39.84K/s) |
| `coarse_50us_1000tasks_8w` | 1P / 8W | **6.45 ms** (0.12%, 155.13K/s) | 6.82 ms (146.64K/s) | 6.46 ms (154.70K/s) | 6.49 ms (154.04K/s) |
| `coarse_100us_500tasks_8w` | 1P / 8W | **6.40 ms** (0.09%, 78.08K/s) | 6.60 ms (75.79K/s) | 6.42 ms (77.84K/s) | 6.42 ms (77.87K/s) |
| `coarse_50us_1000tasks_16w` | 1P / 16W | **3.81 ms** (0.66%, 262.44K/s) | 4.64 ms (215.51K/s) | 3.93 ms (254.47K/s) | 3.81 ms (262.65K/s) |
| `coarse_100us_500tasks_16w` | 1P / 16W | **3.73 ms** (0.51%, 134.12K/s) | 3.98 ms (125.50K/s) | 3.84 ms (130.17K/s) | 3.71 ms (134.92K/s) |
| `fine_0us_10k_1P_8W` | 1P / 8W | 2.03 ms (2.99%, 4.94M/s) | **334.96 us** (29.85M/s) | 3.10 ms (3.22M/s) | 22.44 ms (445.62K/s) |
| `fine_0us_10k_8P_8W` | 8P / 8W | **2.23 ms** (11.53%, 4.49M/s) | 5.65 ms (1.77M/s) | 3.42 ms (2.93M/s) | 2.54 ms (3.93M/s) |
| `fine_1us_4k_1P_8W` | 1P / 8W | **1.05 ms** (11.65%, 3.82M/s) | 1.98 ms (2.02M/s) | 1.12 ms (3.56M/s) | 7.08 ms (564.76K/s) |
| `fine_1us_4k_8P_8W` | 8P / 8W | **1.41 ms** (5.06%, 2.83M/s) | 2.95 ms (1.36M/s) | 1.82 ms (2.20M/s) | 4.11 ms (972.78K/s) |
| `nested_fork_join_64x64_1us` | 1P / 8W | 1.52 ms (3.77%, 2.70M/s) | **639.38 us** (6.41M/s) | 777.54 us (5.27M/s) | 4.42 ms (927.21K/s) |
| `static_dag_16stage_4branch_x20` | 1P / 8W | 5.90 ms (0.96%, 274.81K/s) | 311.12 us (5.21M/s) | **286.50 us** (5.65M/s) | N/A |

### Concurrent Queue Comparison (`queue_comparison_benchmark`)

Note semantic differences: `job_queue` preserves strict FIFO under a mutex, `detail::lockfree_job_queue` provides segment-order lock-free MPMC, `adaptive_job_queue` switches between strict FIFO (`accuracy_first`) and lock-free MPMC (`performance_first`), and `moodycamel::ConcurrentQueue` provides lock-free per-producer FIFO.

| Benchmark Mode | Threads | `job_queue` | `detail::lockfree_job_queue` | `adaptive (accuracy_first)` | `adaptive (performance_first)` | `moodycamel::ConcurrentQueue` |
|---|---:|---:|---:|---:|---:|---:|
| Pointer cycling | 1T | 88.91M/s | 82.10M/s | 67.53M/s | 31.71M/s | **108.97M/s** |
| Pointer cycling | 4T | 20.96M/s | **24.62M/s** | 15.30M/s | 23.15M/s | 18.68M/s |
| Pointer cycling | 8T | **26.24M/s** | 11.47M/s | 19.56M/s | 9.87M/s | 9.46M/s |
| Pointer cycling | 16T | **31.23M/s** | 11.14M/s | 23.65M/s | 10.99M/s | 9.46M/s |
| Alloc-inclusive (`std::make_unique<job>`) | 1T | 33.95M/s | 33.34M/s | 30.39M/s | 19.64M/s | **38.15M/s** |
| Alloc-inclusive (`std::make_unique<job>`) | 4T | 5.98M/s | 16.62M/s | 5.37M/s | **17.07M/s** | 15.83M/s |
| Alloc-inclusive (`std::make_unique<job>`) | 8T | 5.14M/s | **9.58M/s** | 4.37M/s | 9.38M/s | 8.75M/s |
| Alloc-inclusive (`std::make_unique<job>`) | 16T | 8.56M/s | 10.02M/s | 7.79M/s | **10.12M/s** | 8.65M/s |

**Key Insights (Pre-`#827`–`#829` Baseline)**:
- Coarse-grained tasks (`50 us`, `100 us`) match `oneTBB`, `Taskflow`, and `BS::thread_pool` within ~1–2% up to 8W, and edge `oneTBB` at 16W (`3.81 ms` vs `4.64 ms`).
- Under 8P/8W multi-producer fine-grained submission (`fine_0us_10k_8P_8W`, `fine_1us_4k_8P_8W`), `thread_system` outperforms `oneTBB`, `Taskflow`, and `BS::thread_pool` on this 14-core host.
- Under single-producer 0us flooding (`334.96 us` `oneTBB` vs `2.03 ms`) and nested fork-join (`639.38 us` `oneTBB` / `777.54 us` `Taskflow` vs `1.52 ms`), work-stealing deques and lock-free pool wiring remain tracked in Epic `#826` (`#827`, `#828`, `#829`).
- On static DAG iteration, `Taskflow` and `oneTBB` reuse compiled graph state (`286.50 us` / `311.12 us`), whereas `thread_system::dag_scheduler` performs `reset+rebuild` (`5.90 ms`).
- Including job heap allocation reduces single-thread queue throughput by ~2.5x across all queues and highlights the contention gap where lock-free MPMC scales better at 4T–16T (`16.62M/s` vs `5.98M/s` at 4T).

---

### Logger Performance Comparison

**High-Contention Scenario**:

| Logger Type | Single Thread | 4 Threads | 8 Threads | 16 Threads | Best Use Case |
|-------------|---------------|-----------|-----------|------------|---------------|
| 🏆 **Thread System Logger** | 4.41M/s | **1.07M/s** | **0.41M/s** | **0.39M/s** | All scenarios (adaptive) |
| 🥈 **Standard Mode** | 4.41M/s | 0.86M/s | 0.23M/s | 0.18M/s | Low concurrency |
| 📊 **Adaptive Benefit** | 0% | **+24%** | **+78%** | **+117%** | Auto-optimization |

---

### Logger vs Industry Standards

**Comparison with spdlog**:

| System | Single-thread | 4 Threads | 8 Threads | Latency | vs Console |
|--------|---------------|-----------|-----------|---------|------------|
| 🐌 **Console** | 583K/s | - | - | 1,716 ns | Baseline |
| 🏆 **TS Logger** | **4.34M/s** | **1.07M/s** | **412K/s** | **148 ns** | 🚀 **7.4x** |
| 📦 **spdlog** | 515K/s | 210K/s | 52K/s | 2,333 ns | 🔴 **0.88x** |
| ⚡ **spdlog async** | **5.35M/s** | 785K/s | 240K/s | - | 🚀 **9.2x** |

**Key Insights**:
- **Single-thread**: spdlog async wins (5.35M/s), TS Logger close (4.34M/s)
- **Multi-thread**: TS Logger with adaptive queues excels
- **Latency**: TS Logger wins with 148ns (**15.7x lower** than spdlog sync)
- **Scalability**: Adaptive mode provides automatic optimization

---

## Real-World Workloads

### Production Use Cases

#### Web Server Request Handling

**Scenario**: Handling HTTP requests with varying complexity

| Request Type | Avg Time | Throughput | Workers | Pool Type |
|-------------|----------|-----------|---------|-----------|
| Static files | 50 μs | 160K req/s | 8 | Standard |
| API calls | 500 μs | 16K req/s | 8 | Standard |
| Database queries | 5 ms | 1.6K req/s | 16 | Typed (Priority) |
| Heavy computation | 50 ms | 160 req/s | 32 | Typed (Background) |

---

#### Game Engine Task Scheduling

**Scenario**: Frame-based task execution (60 FPS target, 16.67ms budget)

| Task Type | Avg Time | Priority | Jobs/Frame | Pool Config |
|-----------|----------|----------|------------|-------------|
| Rendering | 8 ms | RealTime | 1 | Typed Pool (6 workers) |
| Physics | 4 ms | RealTime | 1 | Typed Pool |
| AI | 2 ms | Batch | 5 | Typed Pool |
| Asset loading | 1 ms | Background | 10 | Typed Pool |

**Result**: Consistent 60 FPS with typed priority scheduling.

---

#### Financial Trading System

**Scenario**: High-frequency trading with microsecond latency requirements

| Operation | Latency (P50) | Latency (P99) | Throughput | Queue Type |
|-----------|--------------|---------------|------------|-----------|
| Market data | 0.8 μs | 2.1 μs | 500K/s | Lock-free |
| Order execution | 1.2 μs | 3.5 μs | 100K/s | Lock-free |
| Risk calculation | 15 μs | 45 μs | 50K/s | Adaptive |
| Reporting | 500 μs | 2 ms | 2K/s | Mutex |

**Key**: Lock-free queues critical for sub-microsecond latency.

---

## Memory Usage

### Memory Baseline

**Thread Pool Memory Footprint**:

| Workers | Creation Time | Memory Usage | Efficiency | Resource Rating |
|---------|---------------|--------------|------------|-----------------|
| 1 | 🟢 **162 ns** | 💚 **1.2 MB** | 💯 **100%** | ⚡ Ultra-light |
| 4 | 🟢 **347 ns** | 💚 **1.8 MB** | 💚 **98%** | ⚡ Very light |
| 8 | 🟡 **578 ns** | 💛 **2.6 MB** | 💚 **96%** | 🔋 Light |
| 16 | 🟡 **1.0 μs** | 🟡 **4.2 MB** | 💛 **94%** | 🔋 Moderate |
| 32 | 🟠 **2.0 μs** | 🟠 **7.4 MB** | 🟡 **88%** | 📊 Heavy |

**Memory Breakdown** (8 workers):
- Thread stack space: ~2.0 MB (256 KB per thread)
- Queue structures: ~0.4 MB
- Management overhead: ~0.2 MB
- **Total**: ~2.6 MB

---

### Memory Efficiency

**Codebase Reduction**:
- Previous version: ~11,400 lines
- Current version: ~2,700 lines
- **Reduction**: ~8,700 lines (76% smaller)

**Benefits**:
- Smaller binary size
- Faster compilation
- Easier maintenance
- Lower memory footprint

---

## Latency Analysis

### Job Scheduling Latency

**End-to-End Job Submission Time**:

| Scenario | P50 | P90 | P99 | P99.9 | Notes |
|----------|-----|-----|-----|-------|-------|
| Standard pool (low load) | 77 ns | 95 ns | 142 ns | 285 ns | Baseline |
| Standard pool (high load) | 85 ns | 120 ns | 210 ns | 450 ns | Under load |
| Adaptive (low contention) | 96 ns | 115 ns | 165 ns | 310 ns | Mutex mode |
| Adaptive (high contention) | 320 ns | 425 ns | 680 ns | 1,200 ns | Lock-free mode |
| Lock-free only | 280 ns | 380 ns | 620 ns | 1,100 ns | Direct lock-free |

**Key Insights**:
- Standard pool: Sub-100ns median latency
- Adaptive queue: Slightly higher latency but better throughput under contention
- P99 latency remains sub-microsecond in most scenarios

---

### Queue Operation Latency

**Individual Queue Operation Timing**:

| Operation | Mutex Queue | Lock-free Queue | Adaptive (low) | Adaptive (high) |
|-----------|------------|-----------------|----------------|-----------------|
| Enqueue | 145 μs | 35 μs | 145 μs | 35 μs |
| Dequeue | 146 μs | 36 μs | 146 μs | 36 μs |
| Empty check | 12 ns | 8 ns | 12 ns | 8 ns |
| Size query | 15 ns | 45 ns | 15 ns | 45 ns |

**Note**: Measurements include full operation overhead, not just queue access.

---

## Optimization Insights

### Performance Tuning Recommendations

#### 1. Choose the Right Queue

```
Low Contention (1-4 threads)
└─ Use: Standard mutex queue or adaptive (auto-selects mutex)
   Benefit: Lower latency, simpler implementation

High Contention (8+ threads)
└─ Use: Lock-free queue or adaptive (auto-selects lock-free)
   Benefit: Better scalability, higher throughput

Variable Load
└─ Use: Adaptive queue (recommended)
   Benefit: Automatic optimization without configuration
```

---

#### 2. Worker Pool Sizing

**Optimal Worker Count**:

```cpp
// CPU-bound tasks
size_t workers = std::thread::hardware_concurrency();

// I/O-bound tasks
size_t workers = std::thread::hardware_concurrency() * 2;

// Mixed workload
size_t workers = std::thread::hardware_concurrency() * 1.5;
```

**Rationale**:
- CPU-bound: Match hardware threads to avoid contention
- I/O-bound: Oversaturate to hide I/O latency
- Mixed: Balance between CPU utilization and I/O waiting

---

#### 3. Batch Processing

**Enable Batch Processing for Throughput**:

```cpp
worker->set_batch_processing(true, 32);  // Process 32 jobs at once
```

**Benefits**:
- Reduces queue lock contention
- Improves cache locality
- Higher throughput (+15-25%)

**Trade-offs**:
- Slightly higher latency for individual jobs
- Better for high-throughput scenarios

---

#### 4. Priority-Based Scheduling

**When to Use Typed Thread Pool**:

- **Real-time systems**: Use `job_types::RealTime` for critical tasks
- **Background processing**: Use `job_types::Background` for low-priority work
- **Mixed workloads**: Combine types for optimal resource allocation

**Performance Impact**:
- Small overhead for type routing (3-9%)
- Significant benefit for priority-sensitive applications
- Real-world measurements show +6.9% improvement

---

### Common Performance Pitfalls

#### Avoid These Mistakes

1. **Too Many Workers**
   - Problem: Excessive context switching
   - Solution: Match hardware thread count for CPU-bound tasks

2. **Blocking Operations in Jobs**
   - Problem: Starves worker threads
   - Solution: Use async I/O or separate I/O thread pool

3. **Small Job Granularity**
   - Problem: Overhead exceeds useful work
   - Solution: Batch small operations or use larger work units

4. **Ignoring Queue Depth**
   - Problem: Unbounded memory growth
   - Solution: Use `job_queue` with `max_size` or `backpressure_job_queue` for rate limiting

---

## Benchmark Methodology

### Test Environment

**Hardware**:
- CPU: Apple M1 (8-core, 4 performance + 4 efficiency cores)
- Clock: 3.2 GHz (performance cores)
- RAM: 16 GB LPDDR4X
- Storage: 512 GB NVMe SSD

**Software**:
- OS: macOS Sonoma 14.x
- Compiler: Apple Clang 15.0
- C++ Standard: C++20
- Optimization: -O3 -DNDEBUG

---

### Measurement Tools

- **High-resolution timing**: `std::chrono::high_resolution_clock`
- **CPU cycles**: x86 RDTSC / ARM equivalent
- **Memory profiling**: Valgrind Massif, Instruments
- **Thread sanitizer**: Clang ThreadSanitizer
- **Statistical analysis**: Multiple runs (n=100), outlier removal

---

### Benchmark Scenarios

1. **Empty Job**: Measures framework overhead
2. **Light Computation**: 1-10 μs of work
3. **Medium Computation**: 100 μs of work
4. **Heavy Computation**: 1-10 ms of work
5. **I/O Simulation**: Sleep-based delays
6. **Mixed Workload**: Combination of above

---

## Continuous Performance Tracking

### CI/CD Integration

**Automated Performance Regression Detection**:
- Every PR targeting `main` runs 5-round interleaved same-runner A/B benchmarking (`Performance Regression` workflow, Mann-Whitney U test)
- Also tracks standalone metrics against [`baseline-reference.json`](../baseline-reference.json) and [BASELINE.md](performance/BASELINE.md)
- Flags wall-clock degradation `>10%` (`p < 0.05`) and deterministic metric shifts `>2%`

**Baseline Thresholds (Post-P0–P3 CI Reference)**:
- Pool Throughput (`ubuntu-24.04` CI): 3.05M–4.90M jobs/s (vs `1.54M jobs/s` pre-optimization baseline)
- P50 Submission Latency: 0.27–0.35 μs (vs `0.43 μs` baseline)
- Lock-free Queue (4T–16T, Xeon 6975P-C): 11.20M–12.87M pairs/s (`352.6–357.4 ns`)
- Memory: <3 MB (8 workers)

---

## Future Benchmark Plans

### Planned Additions

1. **Epic `#826` Concurrency Improvements**: Lock-free/adaptive queue pool wiring (`#827`), local-deque work stealing (`#828`), and thread-local job slab allocator (`#829`)
2. **External Comparison Suite (`tests/benchmarks/external_comparison/`)**: Expand cross-platform Linux CI reports against `oneTBB`, `Taskflow`, `BS::thread_pool`, and `moodycamel::ConcurrentQueue`
3. **NUMA-Aware Benchmarks**: Multi-socket server performance
4. **Tail Latency**: Deep dive into P99.99 latencies under sustained load
5. **Cross-Platform**: Linux and Windows benchmark parity

---

## Summary

### Key Takeaways

1. **Strong Performance**
   - 3.05M–4.90M jobs/s CI throughput (`ubuntu-24.04`, up from `1.54M jobs/s` baseline)
   - 0.27–0.35 μs P50 submission latency and ~7.4x cumulative 8-worker speedup
   - Minimal memory footprint (<3 MB)

2. **High-Contention Lock-Free Throughput**
   - 256-slot segmented MPMC queue delivers 11.20M–12.87M pairs/s at 4T–16T on Xeon 6975P-C (~2.9–3.1x over `job_queue`) and 16.62M/s vs 5.98M/s at 4T in alloc-inclusive Apple M4 Max comparisons
   - `adaptive_job_queue` reaches 13.08M–14.29M pairs/s (Xeon) and 17.07M/s (4T alloc-inclusive, Apple M4 Max) in lock-free mode
   - Zero configuration required with automatic mode selection

3. **Verified External Comparison Baseline**
   - Same-machine comparison harness (`tests/benchmarks/external_comparison/`) evaluates `thread_system` against `oneTBB`, `Taskflow`, `BS::thread_pool`, and `moodycamel::ConcurrentQueue`
   - Matches or edges all tested libraries on coarse-grained (`50 us`–`100 us`) and multi-producer (`8P/8W`) workloads, while documenting single-producer 0us, fork-join, and DAG reuse gaps

4. **Flexible Architecture**
   - Multiple queue implementations for different scenarios
   - O(1) aging unregister and fixed `job_types` queues in `typed_thread_pool`
   - Modular design (logger/monitoring separate)

---

**See Also**:
- [Feature Documentation](FEATURES.md)
- [Performance Baseline](performance/BASELINE.md)
- [Architecture Guide](ARCHITECTURE.md)
- [Optimization Guide](advanced/PERFORMANCE.md)

---

**Last Updated**: 2026-12-30
**Maintained by**: kcenon@naver.com
