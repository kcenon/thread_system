---
doc_id: "THR-PERF-007"
doc_title: "Baseline Performance Metrics"
doc_version: "2.0.0"
doc_date: "2026-12-20"
doc_status: "Accepted"
project: "thread_system"
category: "PERF"
---

# Baseline Performance Metrics

> **SSOT**: This document is the single source of truth for **Baseline Performance Metrics**.

**Document Version**: 2.0
**Created**: 2025-10-07
**Updated**: 2026-12-20
**System**: thread_system
**Purpose**: Establish pre-optimization baseline performance metrics (`origin/main`, commit `3e90a0b4`) and compare against Tier 1 optimizations (`#807`, `#808`, `#809`)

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

## 1. Ubuntu 24.04 Baseline (`origin/main`) and Observed Warmup Comparison

The full 28-case pre-optimization baseline (`origin/main`) is recorded in `baseline-reference.json`. Partial warmup values captured on `ubuntu-24.04` before the 30-minute job limit are listed alongside; the interleaved 5-round A/B report on PR `#810` verifies full multi-round medians after excluding pathological 1 ms busy-wait drain loops.

| Benchmark | Baseline CPU Time (ns) | Baseline Real Time (ns) | Baseline Items/sec | Warmup Improved CPU Time (ns) | Warmup Delta |
|---|---:|---:|---:|---:|---:|
| `BM_ThreadPoolCreation/1` | 891.14 | 891.22 | 1,122,153 | 901.36 | +1.15% |
| `BM_ThreadPoolCreation/2` | 1,025.03 | 1,025.04 | 975,579 | 1,068.93 | +4.28% |
| `BM_ThreadPoolCreation/4` | 1,315.67 | 1,315.69 | 760,069 | 1,384.20 | +5.21% |
| `BM_ThreadPoolCreation/8` | 1,931.63 | 1,931.67 | 517,698 | 2,045.86 | +5.91% |
| `BM_ThreadPoolCreation/16` | 3,246.20 | 3,246.29 | 308,053 | 3,390.41 | +4.44% |
| `BM_EmptyJobSubmission/1` | 420.55 | 423.62 | 2,377,835 | 440.42 | +4.72% |
| `BM_EmptyJobSubmission/2` | 743.51 | 783.00 | 1,344,969 | 458.30 | -38.36% |
| `BM_EmptyJobSubmission/4` | 799.31 | 914.20 | 1,251,080 | 1,866.56 | +133.52% |
| `BM_EmptyJobSubmission/8` | 1,092.29 | 1,544.91 | 915,505 | 3,974.00 | +263.82% |
| `BM_JobThroughput/1/0` | 470.85 | 474.76 | 627,619 | 448.23 | -4.80% |
| `BM_JobThroughput/2/0` | 460.49 | 489.40 | 1,537,891 | 518.07 | +12.50% |
| `BM_JobThroughput/4/0` | 1,136.37 | 1,263.56 | 879,998 | 1,917.69 | +68.76% |
| `BM_JobThroughput/8/0` | 1,578.50 | 2,080.98 | 633,514 | 3,905.11 | +147.39% |
| `BM_JobThroughput/8/1` | 1,021.47 | 1,387.31 | 977,715 | 3,230.55 | +216.26% |
| `BM_JobThroughput/8/10` | 351.90 | 1,057.37 | 940,493 | 252.89 | -28.14% |
| `BM_JobThroughput/8/100` | 279.53 | 726.40 | 91,399 | 196.85 | -29.58% |
| `BM_JobThroughput/8/1000` | 224.32 | 542.54 | 8,595 | 189.09 | -15.71% |
| `BM_BatchJobSubmission/4/10` | 4,823.57 | 5,398.54 | 2,073,153 | 11,011.80 | +128.29% |
| `BM_BatchJobSubmission/4/100` | 44,238.03 | 50,284.91 | 2,260,499 | 38,365.94 | -13.27% |
| `BM_BatchJobSubmission/4/1000` | 416,938.23 | 449,811.21 | 2,398,437 | 312,757.72 | -24.99% |
| `BM_BatchJobSubmission/8/10` | 4,399.42 | 6,392.95 | 2,273,026 | 21,518.85 | +389.13% |
| `BM_BatchJobSubmission/8/100` | 32,903.96 | 49,101.20 | 3,039,147 | 33,249.66 | +1.05% |
| `BM_BatchJobSubmission/8/1000` | 428,064.13 | 513,967.45 | 2,336,099 | 188,237.66 | -56.03% |
| `BM_ScalingEfficiency/1` | 4,408,253.21 | 4,408,491.59 | 2,268,472 | 1,952,250.58 | -55.71% |
| `BM_ScalingEfficiency/2` | 2,852,481.09 | 2,852,672.70 | 3,505,720 | 475,741.12 | -83.32% |
| `BM_ScalingEfficiency/4` | 592,841.66 | 611,103.00 | 16,867,910 | 17,962.73 | -96.97% |
| `BM_ScalingEfficiency/8` | 243,992.98 | 260,063.30 | 40,984,786 | N/A (timeout) | N/A |
| `BM_ScalingEfficiency/16` | 61,518.75 | 124,380.40 | 162,552,073 | N/A (timeout) | N/A |

---

## 2. Apple Silicon Baseline (`origin/main`) vs Improved Comparison

### 2.1 Thread Pool Benchmarks (`gbench_thread_pool`, CPU time lower is better)

| Benchmark | Baseline CPU (ns) | Improved CPU (ns) | Delta | Baseline Items/sec | Improved Items/sec |
|---|---:|---:|---:|---:|---:|
| `BM_ThreadPoolCreation/1` | 563.89 | 576.85 | +2.30% | 1,773,394 | 1,733,556 |
| `BM_ThreadPoolCreation/2` | 731.98 | 752.38 | +2.79% | 1,366,157 | 1,329,109 |
| `BM_ThreadPoolCreation/4` | 1,097.68 | 1,121.79 | +2.20% | 911,016 | 891,433 |
| `BM_ThreadPoolCreation/8` | 1,773.82 | 1,774.82 | +0.06% | 563,755 | 563,437 |
| `BM_ThreadPoolCreation/16` | 3,099.05 | 3,053.17 | -1.48% | 322,680 | 327,528 |
| `BM_EmptyJobSubmission/1` | 117.91 | 110.96 | -5.89% | 8,480,728 | 9,011,969 |
| `BM_EmptyJobSubmission/2` | 235.88 | 146.84 | -37.75% | 4,239,428 | 6,810,011 |
| `BM_EmptyJobSubmission/4` | 396.95 | 225.10 | -43.29% | 2,519,211 | 4,442,421 |
| `BM_EmptyJobSubmission/8` | 1,135.39 | 1,097.55 | -3.33% | 880,753 | 911,116 |
| `BM_JobThroughput/1/0` | 105.51 | 112.76 | +6.87% | 598,981 | 8,465,681 |
| `BM_JobThroughput/2/0` | 240.57 | 144.93 | -39.76% | 1,657,444 | 6,897,123 |
| `BM_JobThroughput/4/0` | 407.38 | 239.04 | -41.32% | 2,454,014 | 4,183,448 |
| `BM_JobThroughput/8/0` | 1,113.88 | 604.56 | -45.73% | 895,718 | 1,654,105 |
| `BM_JobThroughput/8/1` | 1,137.88 | 546.57 | -51.97% | 878,810 | 1,829,416 |
| `BM_JobThroughput/8/10` | 396.33 | 177.55 | -55.20% | 1,372,151 | 3,702,064 |
| `BM_JobThroughput/8/100` | 160.81 | 144.84 | -9.93% | 352,807 | 188,585 |
| `BM_JobThroughput/8/1000` | 145.53 | 122.29 | -15.97% | 15,617 | 12,623 |
| `BM_BatchJobSubmission/4/10` | 1,601.84 | 1,193.77 | -25.47% | 6,242,822 | 8,376,799 |
| `BM_BatchJobSubmission/4/100` | 7,158.80 | 6,362.32 | -11.13% | 13,968,813 | 15,717,545 |
| `BM_BatchJobSubmission/4/1000` | 58,821.24 | 46,212.29 | -21.44% | 17,000,663 | 21,639,266 |
| `BM_BatchJobSubmission/8/10` | 5,014.61 | 3,280.04 | -34.59% | 1,994,174 | 3,048,742 |
| `BM_BatchJobSubmission/8/100` | 15,205.01 | 12,699.61 | -16.48% | 6,576,781 | 7,874,258 |
| `BM_BatchJobSubmission/8/1000` | 92,280.89 | 52,459.87 | -43.15% | 10,836,480 | 19,062,190 |
| `BM_ScalingEfficiency/1` | 14,447,500.00 | 10,940,285.71 | -24.28% | 692,161 | 914,053 |
| `BM_ScalingEfficiency/2` | 7,788,611.11 | 5,580,125.00 | -28.36% | 1,283,926 | 1,792,075 |
| `BM_ScalingEfficiency/4` | 588,286.20 | 180,592.09 | -69.30% | 16,998,529 | 55,373,412 |
| `BM_ScalingEfficiency/8` | 49,593.32 | 31,892.26 | -35.69% | 201,640,064 | 313,555,743 |
| `BM_ScalingEfficiency/16` | 35,239.70 | 21,124.33 | -40.06% | 283,770,901 | 473,387,899 |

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

## How to Run Benchmarks

```bash
cd thread_system
cmake -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_WITH_COMMON_SYSTEM=ON -DBUILD_BENCHMARKS=ON -DBUILD_TESTING=OFF -DBUILD_INTEGRATION_TESTS=OFF
cmake --build build --target gbench_thread_pool queue_contention_benchmark -j
./build/bin/gbench_thread_pool --benchmark_format=json --benchmark_out=current.json --benchmark_min_time=0.1s
python3 scripts/benchmark_compare.py baseline-reference.json current.json
python3 scripts/check_performance_regression.py --current current.json --baseline baseline-reference.json --threshold 5.0 --output regression-report.md
```

---

## Historical Changes

| Date | Version | Change | Impact | Approved By |
|------|---------|--------|--------|-------------|
| 2025-10-07 | 1.0 | Initial baseline template created | N/A | Initial setup |
| 2026-12-20 | 2.0 | Recorded `origin/main` baseline (`3e90a0b4`) in `baseline-reference.json` and added Tier 1 (`#807`/`#808`/`#809`) comparison | Baseline established | Release validation |
