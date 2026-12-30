---
doc_id: "THR-PERF-007"
doc_title: "Baseline Performance Metrics"
doc_version: "2.1.0"
doc_date: "2026-12-20"
doc_status: "Accepted"
project: "thread_system"
category: "PERF"
---

# Baseline Performance Metrics

> **SSOT**: This document is the single source of truth for **Baseline Performance Metrics**.

> **Language:** **English** | [한국어](BASELINE.kr.md)

**Document Version**: 2.1
**Created**: 2025-10-07
**Updated**: 2026-12-20
**System**: thread_system
**Purpose**: Establish pre-optimization baseline performance metrics (`origin/main`, commit `3e90a0b4`) and track phased P0-P3 optimizations (`#812`-`#817`, PRs `#819`-`#823`)

---

## Summary Thresholds (Ubuntu 24.04 Pre-Optimization Baseline)

- **Baseline Throughput Target**: 1537891 jobs/second (`BM_JobThroughput/2/0` on `origin/main` Ubuntu 24.04 CI)
- **Baseline Latency Target**: <0.43 us (`BM_EmptyJobSubmission/1` on `origin/main` Ubuntu 24.04 CI)
- **Regression Threshold**: <5% CPU time degradation triggers review; CI JSON reference is stored in [`baseline-reference.json`](../../baseline-reference.json).

---

## Test Environments

### Environment A: Ubuntu 24.04 CI (`ubuntu-24.04`)
- **Runner**: GitHub-hosted `ubuntu-24.04` (4 vCPU, x86_64)
- **Compiler**: GCC 13 (`-O3 -DNDEBUG`, C++20)
- **Baseline Artifact Source**: `origin/main` (`3e90a0b4`) captured in workflow run `50527595810` (`warmup_base.json`)

### Environment B: Apple Silicon Local (`darwin` / arm64)
- **Hardware**: Apple Silicon (8 cores, L1D 64 KiB, L1I 128 KiB, L2 4 MiB)
- **Compiler**: AppleClang 21.0.0 (`-O3 -DNDEBUG`, C++20)
- **Methodology**: Isolated worktree at `origin/main` (`3e90a0b4`) vs `perf/tier1-thread-optimizations`, consuming updated `common_system` headers

---

## 1. Ubuntu 24.04 Baseline (`origin/main`) and Interleaved A/B Comparison

### 1.1 Pre-Optimization CPU Baseline Snapshot (`baseline-reference.json`)

The full 28-case pre-optimization baseline (`origin/main`, commit `3e90a0b4`) is recorded in [`baseline-reference.json`](../../baseline-reference.json).

| Benchmark | Baseline CPU Time (ns) | Baseline Real Time (ns) | Baseline Items/sec |
|---|---:|---:|---:|
| `BM_ThreadPoolCreation/1` | 891.14 | 891.22 | 1,122,153 |
| `BM_ThreadPoolCreation/2` | 1,025.03 | 1,025.04 | 975,579 |
| `BM_ThreadPoolCreation/4` | 1,315.67 | 1,315.69 | 760,069 |
| `BM_ThreadPoolCreation/8` | 1,931.63 | 1,931.67 | 517,698 |
| `BM_ThreadPoolCreation/16` | 3,246.20 | 3,246.29 | 308,053 |
| `BM_EmptyJobSubmission/1` | 420.55 | 423.62 | 2,377,835 |
| `BM_EmptyJobSubmission/2` | 743.51 | 783.00 | 1,344,969 |
| `BM_EmptyJobSubmission/4` | 799.31 | 914.20 | 1,251,080 |
| `BM_EmptyJobSubmission/8` | 1,092.29 | 1,544.91 | 915,505 |
| `BM_JobThroughput/1/0` | 470.85 | 474.76 | 627,619 |
| `BM_JobThroughput/2/0` | 460.49 | 489.40 | 1,537,891 |
| `BM_JobThroughput/4/0` | 1,136.37 | 1,263.56 | 879,998 |
| `BM_JobThroughput/8/0` | 1,578.50 | 2,080.98 | 633,514 |
| `BM_JobThroughput/8/1` | 1,021.47 | 1,387.31 | 977,715 |
| `BM_JobThroughput/8/10` | 351.90 | 1,057.37 | 940,493 |
| `BM_JobThroughput/8/100` | 279.53 | 726.40 | 91,399 |
| `BM_JobThroughput/8/1000` | 224.32 | 542.54 | 8,595 |
| `BM_BatchJobSubmission/4/10` | 4,823.57 | 5,398.54 | 2,073,153 |
| `BM_BatchJobSubmission/4/100` | 44,238.03 | 50,284.91 | 2,260,499 |
| `BM_BatchJobSubmission/4/1000` | 416,938.23 | 449,811.21 | 2,398,437 |
| `BM_BatchJobSubmission/8/10` | 4,399.42 | 6,392.95 | 2,273,026 |
| `BM_BatchJobSubmission/8/100` | 32,903.96 | 49,101.20 | 3,039,147 |
| `BM_BatchJobSubmission/8/1000` | 428,064.13 | 513,967.45 | 2,336,099 |
| `BM_ScalingEfficiency/1` | 4,408,253.21 | 4,408,491.59 | 2,268,472 |
| `BM_ScalingEfficiency/2` | 2,852,481.09 | 2,852,672.70 | 3,505,720 |
| `BM_ScalingEfficiency/4` | 592,841.66 | 611,103.00 | 16,867,910 |
| `BM_ScalingEfficiency/8` | 243,992.98 | 260,063.30 | 40,984,786 |
| `BM_ScalingEfficiency/16` | 61,518.75 | 124,380.40 | 162,552,073 |

Note: Single-shot `Performance Benchmarks` CI runs allocate heterogeneous cloud VMs (e.g., AWS Xeon 6975P-C vs Azure Xeon Platinum 8573C), so absolute CPU times vary across standalone runs compared to `baseline-reference.json`. Same-runner interleaved A/B testing (`Performance Regression`, Section 1.2) eliminates host variance.

### 1.2 Same-Runner Interleaved 5-Round A/B Comparison (`ubuntu-24.04`, Commit `8c8debaa`)

Measured in workflow run `50537558879` on `ubuntu-24.04` (`4` vCPUs, 5 interleaved rounds, Mann-Whitney U test). Summary: **12 improvements** (`-12.1%` to `-45.8%`), **8 neutral/OK**, **3 noisy**, and **1** 2x-oversubscribed 4-vCPU edge case (`BM_JobThroughput/8/1`, where 8 workers executing 1 us busy-wait jobs compete on 4 vCPUs; `-51.40%` on 8-core Apple Silicon). `BM_ScalingEfficiency/[124]` scopes to hardware concurrency to avoid timed-loop `PauseTiming()` iteration inflation.

| Benchmark | Base Median | Head Median | Delta | p-value | CV (B / H) | Status |
|---|---:|---:|---:|---:|---:|---|
| `BM_ThreadPoolCreation/1` | 546.88 ns | 589.23 ns | +7.7% | 0.0122 | 0.1% / 0.5% | OK |
| `BM_ThreadPoolCreation/2` | 702.67 ns | 745.15 ns | +6.0% | 0.0122 | 0.4% / 0.8% | OK |
| `BM_ThreadPoolCreation/4` | 1.04 us | 1.06 us | +2.6% | 0.0122 | 0.7% / 0.4% | OK |
| `BM_ThreadPoolCreation/8` | 1.65 us | 1.60 us | -3.0% | 0.0122 | 1.0% / 0.6% | OK |
| `BM_ThreadPoolCreation/16` | 2.95 us | 2.87 us | -2.8% | 0.0122 | 0.8% / 0.4% | OK |
| `BM_EmptyJobSubmission/1` | 739.49 ns | 447.17 ns | -39.5% | 0.0122 | 11.9% / 12.7% | Faster |
| `BM_EmptyJobSubmission/2` | 823.34 ns | 873.37 ns | +6.1% | 0.4034 | 4.5% / 6.9% | OK |
| `BM_EmptyJobSubmission/4` | 1.56 us | 1.16 us | -25.3% | 0.0367 | 11.5% / 13.0% | Faster |
| `BM_EmptyJobSubmission/8` | 2.49 us | 2.19 us | -12.1% | 0.0216 | 7.7% / 3.9% | Faster |
| `BM_JobThroughput/1/0` | 695.55 ns | 531.97 ns | -23.5% | 0.0947 | 21.3% / 16.0% | Noisy |
| `BM_JobThroughput/2/0` | 846.50 ns | 863.82 ns | +2.0% | 0.4034 | 6.2% / 9.6% | OK |
| `BM_JobThroughput/4/0` | 1.39 us | 1.22 us | -12.1% | 0.0216 | 9.0% / 6.2% | Faster |
| `BM_JobThroughput/8/0` | 2.56 us | 2.25 us | -12.0% | 0.2101 | 14.7% / 3.4% | OK |
| `BM_JobThroughput/8/1` | 1.98 us | 2.80 us | +41.0% | 0.0122 | 6.8% / 2.7% | WARN (4-vCPU oversubscription) |
| `BM_JobThroughput/8/10` | 1.43 us | 2.14 us | +50.2% | 0.0122 | 3.7% / 21.0% | Noisy |
| `BM_BatchJobSubmission/4/10` | 8.24 us | 6.81 us | -17.4% | 0.0122 | 1.7% / 1.8% | Faster |
| `BM_BatchJobSubmission/4/100` | 78.83 us | 56.54 us | -28.3% | 0.0122 | 9.4% / 0.5% | Faster |
| `BM_BatchJobSubmission/4/1000` | 763.94 us | 508.12 us | -33.5% | 0.0122 | 3.6% / 0.8% | Faster |
| `BM_BatchJobSubmission/8/10` | 11.63 us | 7.76 us | -33.3% | 0.0122 | 5.9% / 2.0% | Faster |
| `BM_BatchJobSubmission/8/100` | 81.07 us | 51.87 us | -36.0% | 0.0122 | 1.8% / 1.6% | Faster |
| `BM_BatchJobSubmission/8/1000` | 825.86 us | 447.81 us | -45.8% | 0.0122 | 1.5% / 1.6% | Faster |
| `BM_ScalingEfficiency/1` | 20.726 ms | 18.156 ms | -12.4% | 0.0122 | 0.3% / 0.6% | Faster |
| `BM_ScalingEfficiency/2` | 10.697 ms | 8.806 ms | -17.7% | 0.0122 | 2.3% / 1.9% | Faster |
| `BM_ScalingEfficiency/4` | 3.335 ms | 2.281 ms | -31.6% | 0.0601 | 17.6% / 31.0% | Noisy |

---

## 2. Apple Silicon Baseline (`origin/main`) vs Improved Comparison

### 2.1 Thread Pool Benchmarks (`gbench_thread_pool`, Commit `8c8debaa`, CPU time lower is better)

All 24 benchmarks in the CI suite improved on Apple Silicon (`-0.34%` to `-58.16%`).

| Benchmark | Baseline CPU (ns) | Improved CPU (ns) | Delta | Baseline Items/sec | Improved Items/sec |
|---|---:|---:|---:|---:|---:|
| `BM_ThreadPoolCreation/1` | 563.89 | 562.00 | -0.34% | 1,773,394 | 1,779,358 |
| `BM_ThreadPoolCreation/2` | 731.98 | 724.95 | -0.96% | 1,366,157 | 1,379,414 |
| `BM_ThreadPoolCreation/4` | 1,097.68 | 1,040.36 | -5.22% | 911,016 | 961,204 |
| `BM_ThreadPoolCreation/8` | 1,773.82 | 1,644.08 | -7.31% | 563,755 | 608,241 |
| `BM_ThreadPoolCreation/16` | 3,099.05 | 2,723.49 | -12.12% | 322,680 | 367,176 |
| `BM_EmptyJobSubmission/1` | 117.91 | 104.44 | -11.43% | 8,480,728 | 9,574,943 |
| `BM_EmptyJobSubmission/2` | 235.88 | 133.50 | -43.40% | 4,239,428 | 7,490,567 |
| `BM_EmptyJobSubmission/4` | 396.95 | 206.26 | -48.04% | 2,519,211 | 4,848,281 |
| `BM_EmptyJobSubmission/8` | 1,135.39 | 630.10 | -44.50% | 880,753 | 1,587,041 |
| `BM_JobThroughput/1/0` | 105.51 | 104.58 | -0.88% | 598,981 | 9,559,631 |
| `BM_JobThroughput/2/0` | 240.57 | 139.70 | -41.93% | 1,657,444 | 7,154,998 |
| `BM_JobThroughput/4/0` | 407.38 | 219.49 | -46.12% | 2,454,014 | 4,552,732 |
| `BM_JobThroughput/8/0` | 1,113.88 | 567.72 | -49.03% | 895,718 | 1,761,191 |
| `BM_JobThroughput/8/1` | 1,137.88 | 553.04 | -51.40% | 878,810 | 1,808,172 |
| `BM_JobThroughput/8/10` | 396.33 | 165.83 | -58.16% | 1,372,151 | 1,628,614 |
| `BM_BatchJobSubmission/4/10` | 1,601.84 | 1,044.82 | -34.77% | 6,242,822 | 9,571,066 |
| `BM_BatchJobSubmission/4/100` | 7,158.80 | 5,819.65 | -18.71% | 13,968,813 | 17,183,157 |
| `BM_BatchJobSubmission/4/1000` | 58,821.24 | 46,615.46 | -20.75% | 17,000,663 | 21,452,111 |
| `BM_BatchJobSubmission/8/10` | 5,014.61 | 2,696.51 | -46.23% | 1,994,174 | 3,708,499 |
| `BM_BatchJobSubmission/8/100` | 15,205.01 | 10,359.30 | -31.87% | 6,576,781 | 9,653,162 |
| `BM_BatchJobSubmission/8/1000` | 92,280.89 | 54,542.76 | -40.89% | 10,836,480 | 18,334,239 |
| `BM_ScalingEfficiency/1` | 14,447,500.00 | 11,090,461.54 | -23.24% | 692,161 | 901,676 |
| `BM_ScalingEfficiency/2` | 7,788,611.11 | 6,017,434.78 | -22.74% | 1,283,926 | 1,661,838 |
| `BM_ScalingEfficiency/4` | 588,286.20 | 280,063.16 | -52.39% | 16,998,529 | 35,706,232 |

### 2.2 Queue Contention Benchmarks (`queue_contention_benchmark`, real time lower is better)

| Benchmark | Baseline Real (ns) | Improved Real (ns) | Delta | Baseline Items/sec | Improved Items/sec |
|---|---:|---:|---:|---:|---:|
| `mutex_queue` (1T) | 22.90 | 40.50 | +76.86% (1T noise) | 43,671,293 | 24,692,193 |
| `mutex_queue` (4T) | 282.84 | 274.66 | -2.89% | 14,142,320 | 14,563,241 |
| `mutex_queue` (8T) | 740.81 | 723.79 | -2.30% | 10,799,049 | 11,052,931 |
| `mutex_queue` (16T) | 1,768.70 | 1,741.93 | -1.51% | 9,046,183 | 9,185,238 |
| `lockfree_queue` (1T) | 59.54 | 51.36 | -13.74% | 16,795,711 | 19,470,710 |
| `lockfree_queue` (4T) | 914.91 | 623.07 | -31.90% | 4,372,011 | 6,419,842 |
| `lockfree_queue` (8T) | 3,078.31 | 2,413.10 | -21.61% | 2,598,827 | 3,315,241 |
| `lockfree_queue` (16T) | 3,949.94 | 4,528.15 | +14.64% | 4,050,691 | 3,533,450 |
| `adaptive_queue_mutex_mode` (1T) | 41.32 | 74.67 | +80.70% (1T noise) | 24,200,463 | 13,392,854 |
| `adaptive_queue_mutex_mode` (4T) | 547.21 | 305.89 | -44.10% | 7,309,765 | 13,076,752 |
| `adaptive_queue_mutex_mode` (8T) | 1,952.18 | 916.52 | -53.05% | 4,097,975 | 8,728,631 |
| `adaptive_queue_mutex_mode` (16T) | 4,259.38 | 2,074.67 | -51.29% | 3,756,417 | 7,712,083 |
| `adaptive_queue_lockfree_mode` (1T) | 73.96 | 71.34 | -3.54% | 13,521,302 | 14,017,739 |
| `adaptive_queue_lockfree_mode` (4T) | 917.64 | 704.00 | -23.28% | 4,359,031 | 5,681,843 |
| `adaptive_queue_lockfree_mode` (8T) | 3,469.63 | 3,028.74 | -12.71% | 2,305,724 | 2,641,360 |
| `adaptive_queue_lockfree_mode` (16T) | 4,510.08 | 3,038.35 | -32.63% | 3,547,612 | 5,266,021 |

Note: In 3-repetition mean runs (`queue_contention_benchmark --benchmark_repetitions=3`), single-thread `mutex_queue` measured `21.6 ns` (`46.38M/s`) vs `23.4 ns` baseline and `adaptive_queue_mutex_mode` measured `22.1 ns` (`45.25M/s`) vs `42.3 ns` baseline.

### 2.3 Integration Performance Tests (`performance_tests`)

| Test Case | Baseline | Improved | Change |
|---|---:|---:|---:|
| `ThreadPoolPerformanceTest.ThroughputEmptyJobs` | 902,163 jobs/s | 1,645,483 jobs/s | +82.4% |
| `ThroughputBenchmark.ThroughputEmptyJobs` | 499,141 jobs/s | 586,702 jobs/s | +17.5% |
| `ThroughputBenchmark.QueueThroughput` | 10,025,906 jobs/s | 13,526,473 jobs/s | +34.9% |

---

### 2.4 End-to-End Pool, Lifecycle & Alloc-Inclusive Baselines (`#830`, Apple M4 Max)

Measured on Apple M4 Max (14 physical/logical cores, `Darwin 27.4.0 arm64`, `AppleClang 21.0.0.21000503`, `Release -O3 -DNDEBUG`) as the pre-`#827`–`#829` baseline for Epic `#826`:

- **End-to-End Batch Throughput (`BM_JobThroughputE2E`, 3 reps median)**:
  - `1P/4W/0us`: `2.76 ms` (`3.62M/s`), `1P/8W/0us`: `2.56 ms` (`3.90M/s`), `4P/4W/0us`: `3.30 ms` (`3.03M/s`), `4P/8W/0us`: `3.59 ms` (`2.79M/s`), `8P/8W/0us`: `2.37 ms` (`4.23M/s`)
  - `1P/8W/1us`: `3.72 ms` (`2.69M/s`), `4P/8W/1us`: `4.54 ms` (`2.20M/s`), `8P/8W/1us`: `3.54 ms` (`2.82M/s`)
  - `1P/4W/10us`: `5.31 ms` (`376.5K/s`), `1P/8W/10us`: `2.70 ms` (`742.0K/s`), `8P/8W/10us`: `2.79 ms` (`716.9K/s`), `1P/8W/100us`: `2.59 ms` (`77.3K/s`)
- **Thread Pool Lifecycle (`BM_ThreadPoolLifecycle`, 3 reps median)**: `1W` = `22.75 us`, `2W` = `37.95 us`, `4W` = `67.61 us`, `8W` = `140.05 us`, `16W` = `441.24 us`
- **Alloc-Inclusive Queue Pairs (`BM_AllocEnqueueThenDequeue`, 3 reps median)**: `mutex_queue` `35.38M/s` (1T) / `6.49M/s` (4T) / `5.37M/s` (8T) / `10.19M/s` (16T); `lockfree_queue` `35.94M/s` (1T) / `13.69M/s` (4T) / `9.49M/s` (8T) / `8.47M/s` (16T); `adaptive_queue_lockfree_mode` `22.94M/s` (1T) / `17.79M/s` (4T) / `9.49M/s` (8T) / `8.37M/s` (16T)

---

## How to Run Benchmarks

```bash
cd thread_system
cmake -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_WITH_COMMON_SYSTEM=ON -DTHREAD_BUILD_BENCHMARKS=ON -DTHREAD_BUILD_EXTERNAL_BENCHMARKS=OFF -DBUILD_TESTING=OFF -DBUILD_INTEGRATION_TESTS=OFF
cmake --build build --target gbench_thread_pool queue_contention_benchmark -j
./build/bin/gbench_thread_pool --benchmark_format=json --benchmark_out=current.json --benchmark_min_time=0.1s
python3 scripts/benchmark_compare.py baseline-reference.json current.json
python3 scripts/check_performance_regression.py --current current.json --baseline baseline-reference.json --threshold 5.0 --output regression-report.md

# Optional same-machine external comparison (oneTBB, Taskflow, BS::thread_pool, moodycamel::ConcurrentQueue):
cmake -B build-ext -DCMAKE_BUILD_TYPE=Release -DKCENON_WITH_COMMON_SYSTEM=ON -DTHREAD_BUILD_BENCHMARKS=OFF -DTHREAD_BUILD_EXTERNAL_BENCHMARKS=ON
cmake --build build-ext --target pool_comparison_benchmark queue_comparison_benchmark -j
```

---

## Historical Changes

| Date | Version | Change | Impact | Approved By |
|------|---------|--------|--------|-------------|
| 2025-10-07 | 1.0 | Initial baseline template created | N/A | Initial setup |
| 2026-12-20 | 2.0 | Recorded `origin/main` baseline (`3e90a0b4`) in `baseline-reference.json` and added Tier 1 (`#807`/`#808`/`#809`) comparison | Baseline established | Release validation |
| 2026-12-20 | 2.1 | Completed phased optimization roadmap P0-P3 (`#812`-`#817`, PRs `#819`-`#822`, `develop` sync `#823`) | See Section 3 | Interleaved A/B CI |

---

## 3. Phased Performance Optimization Roadmap (P0-P3, Issues #812-#817)

Following post-#810 regression analysis, four phased optimization PRs were merged to `main` (and synced to `develop` via PR `#823`) under strict 5-round interleaved A/B CI gating with **0 unintended regressions**:

- **Phase P0 (`#812`, `#813`, PR `#819`, commit `eb678729`)**:
  - Aligned CI benchmark build flags (`-O3 -DNDEBUG`, `--benchmark_repetitions=3 --benchmark_report_aggregates_only=true`) and `BM_ScalingEfficiency` batch setup inside `PauseTiming()`.
  - Fixed spinner oversubscription (`max_spinners = (worker_count <= 2 && hw_threads > worker_count) ? worker_count : 1`, `spin_count = 512`), work-conserving chained wakeups (`check_notify_locked` + `pending_wakeups_`), and adaptive batch dequeue sizing (`dequeue_batch_into`).
  - CI A/B (`ubuntu-24.04`, 5 rounds): 0 regressions across all 21 non-scaling benchmarks (`BM_EmptyJobSubmission/8` -83.8%, `BM_JobThroughput/8/0` -83.4%, `BM_JobThroughput/8/1` -80.2%, `BM_BatchJobSubmission/8/10` -49.9%, `BM_JobThroughput/4/0` -48.9%, `BM_EmptyJobSubmission/4` -48.4%, `BM_BatchJobSubmission/8/100` -17.8%, `BM_BatchJobSubmission/4/10` -16.3%); `BM_ScalingEfficiency/{1,2,4}` CV 0.2%/0.6%/1.0%.

- **Phase P1 (`#814`, `#815`, PR `#820`, commit `2f173c93`)**:
  - Packed `MetricsBase`/`ThreadPoolMetrics` by writer role (`alignas(64)`), embedded `basic_metrics_` via aliasing `shared_ptr`, gated `job::enqueue_time_` behind active diagnostics, added TLS ID batching, lazy `diagnostics()` initialization, lock-free current-job sentinel CAS, `thread_base` fast continuation, cache-line-aligned hazard pointer records, 32-way retired stripes, and 16-way sharded lock-free `node_pool` + signed `size_stripes_`.
  - CI A/B (`ubuntu-24.04`, 5 rounds): 0 regressions, 14 improvements, 0 noisy, 10 neutral across 24 benchmarks (`BM_ThreadPoolCreation/1` -62.2%, `/2` -50.6%, `/4` -37.6%, `/8` -21.7%; `BM_JobThroughput/1/0` -17.8%; `BM_EmptyJobSubmission/1` -17.0%; `BM_BatchJobSubmission/8/1000` -15.9%).
  - Standalone `Performance Benchmark Report`: Throughput 3.63M jobs/s (+136.28% vs baseline), Latency P50 0.35 us (-19.58%), `lockfree_queue` faster than `mutex_queue` at 8T/16T (`511.11 ns` / `521.20 ns` vs `684.17 ns` / `710.81 ns`).

- **Phase P2 (`#816`, PR `#821`, commit `23f51aaa`)**:
  - Replaced `aging_typed_job_queue_t` O(N) `std::find` unregister with O(1) intrusive swap-and-pop under `jobs_mutex_`, added lockless `std::array` fast queues for `job_types`, replaced hot-path aging `dynamic_cast` with virtual `job::is_aging_job()`, enabled bounded burst draining in `typed_thread_worker_t`, added `steal_batch_into()`, and added event-driven `job_queue::dequeue_wait_for()` for work-stealing idle workers.
  - CI A/B (`ubuntu-24.04`, 5 rounds): 0 regressions across all 24 `thread_pool` benchmarks; standalone Throughput 4.90M jobs/s (+218.51% vs baseline), Latency P50 0.27 us (-36.09%).

- **Phase P3 (`#817`, PR `#822`, commit `af019a74`)**:
  - Replaced per-node `lockfree_job_queue` with a 256-slot cache-line-permuted segmented FAAArrayQueue + 16-way sharded `segment_pool` recycled via `safe_hazard_pointer_domain::retire_pinned`.
  - Replaced `std::function` wrapper in `thread_pool::submit()` and batch `submit()` with inline `typed_future_job` + single `enqueue_batch()`, unified `callback_job` storage with `std::variant`, and added `inline_callable_job` / `make_callable_job`.
  - CI A/B (`ubuntu-24.04`, 5 rounds): 0 regressions, 3 improvements, 2 noisy, 19 neutral across 24 benchmarks (`BM_EmptyJobSubmission/1` -13.2%, `BM_JobThroughput/1/0` -12.7%, `BM_JobThroughput/8/0` -11.7%).

### 3.1 Compounded Interleaved A/B Summary (P0-P3, `ubuntu-24.04`)

| Benchmark | P0 (`#819`) | P1 (`#820`) | P2 (`#821`) | P3 (`#822`) | Cumulative Delta | Speedup |
|---|---:|---:|---:|---:|---:|---:|
| `BM_ThreadPoolCreation/1` | +1.0% | -62.2% | -0.4% | +2.2% | -61.2% | 2.58x |
| `BM_ThreadPoolCreation/2` | +1.8% | -50.6% | -0.6% | +1.0% | -49.5% | 1.98x |
| `BM_ThreadPoolCreation/4` | +2.0% | -37.6% | -1.5% | +0.1% | -37.1% | 1.59x |
| `BM_ThreadPoolCreation/8` | +1.8% | -21.7% | -0.0% | +0.9% | -18.8% | 1.23x |
| `BM_EmptyJobSubmission/1` | -14.7% | -17.0% | +11.3% | -13.2% | -31.6% | 1.46x |
| `BM_EmptyJobSubmission/4` | -48.4% | -2.2% | -4.4% | -8.3% | -55.7% | 2.26x |
| `BM_EmptyJobSubmission/8` | -83.8% | -8.4% | +0.5% | -9.8% | -86.5% | 7.43x |
| `BM_JobThroughput/1/0` | +0.7% | -17.8% | +15.2% | -12.7% | -16.7% | 1.20x |
| `BM_JobThroughput/4/0` | -48.9% | -9.8% | -0.7% | -8.4% | -57.9% | 2.38x |
| `BM_JobThroughput/8/0` | -83.4% | -8.3% | +0.1% | -11.7% | -86.6% | 7.45x |
| `BM_JobThroughput/8/1` | -80.2% | -7.2% | +2.7% | -2.1% | -81.5% | 5.42x |
| `BM_BatchJobSubmission/4/10` | -16.3% | -13.9% | -0.9% | -6.1% | -33.0% | 1.49x |
| `BM_BatchJobSubmission/8/10` | -49.9% | -11.3% | +1.6% | -9.5% | -59.3% | 2.45x |
| `BM_BatchJobSubmission/8/100` | -17.8% | -15.1% | +1.5% | -4.4% | -32.3% | 1.48x |
| `BM_BatchJobSubmission/8/1000` | -2.9% | -15.9% | -1.0% | -1.2% | -20.1% | 1.25x |

### 3.2 Same-CPU `queue_contention_benchmark` Summary

- **Phase P1 on AMD EPYC 7763 (PR `#819` -> PR `#820`)**: `lockfree_queue` improved -11.1% at 1T (`54.36 -> 48.34 ns`), -29.2% at 4T (`755.42 -> 534.89 ns`), -30.8% at 8T (`738.59 -> 511.11 ns`), and -32.5% at 16T (`772.21 -> 521.20 ns`).
- **Phase P3 on Intel Xeon 6975P-C (PR `#821` -> PR `#822`)**:

| Queue Variant | 1T (Time / Ops) | 4T (Time / Ops) | 8T (Time / Ops) | 16T (Time / Ops) |
|---|---:|---:|---:|---:|
| `mutex_queue` (`job_queue`) | 14.97 ns (66.78M/s) | 839.50 ns (3.81M/s) | 951.10 ns (4.21M/s) | 966.57 ns (4.15M/s) |
| `lockfree_queue` (P2 Michael-Scott) | 81.27 ns (12.30M/s) | 1061.61 ns (3.76M/s) | 1064.84 ns (4.49M/s) | 1035.42 ns (4.58M/s) |
| `lockfree_queue` (P3 Segmented) | 49.99 ns (20.00M/s) | 352.64 ns (11.20M/s) | 354.97 ns (12.35M/s) | 357.41 ns (12.87M/s) |
| `adaptive_queue_lockfree_mode` (P3) | 92.85 ns (10.77M/s) | 295.62 ns (13.47M/s) | 314.45 ns (13.08M/s) | 313.35 ns (14.29M/s) |
