# External Comparison Benchmarks

Opt-in same-machine benchmark suite comparing `thread_system` against pinned releases of:

- `oneTBB` (`v2022.0.0`)
- `Taskflow` (`v3.9.0`)
- `BS::thread_pool` (`v5.0.0`)
- `moodycamel::ConcurrentQueue` (`v1.0.4`)

This target is **disabled by default** (`-DTHREAD_BUILD_EXTERNAL_BENCHMARKS=OFF`) so standard builds and PR CI do not download or compile third-party comparison libraries.

## Building

```bash
cmake -B build-ext -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DKCENON_WITH_COMMON_SYSTEM=ON \
  -DBUILD_TESTING=OFF \
  -DBUILD_INTEGRATION_TESTS=OFF \
  -DTHREAD_BUILD_EXTERNAL_BENCHMARKS=ON
cmake --build build-ext --target external_comparison_benchmarks -j
```

## Running

```bash
./build-ext/bin/pool_comparison_benchmark --reps 5 \
  --json pool-comparison.json --markdown pool-comparison.md

./build-ext/bin/queue_comparison_benchmark --reps 5 \
  --json queue-comparison.json --markdown queue-comparison.md
```

CLI flags:
- `--reps N` — Number of repetitions per workload (default: `5`; median, IQR, and CV% are reported).
- `--json <path>` — Write machine-readable JSON output including hardware metadata and raw samples.
- `--markdown <path>` — Write formatted Markdown report.
- `--filter <substr>` — Run only scenarios whose name contains `<substr>`.

## Workloads

### `pool_comparison_benchmark`
- **(a) Coarse tasks**: `50 us` (1,000 tasks) and `100 us` (500 tasks) across 4, 8, and 16 workers.
- **(b) Fine-grained dynamic E2E**: `0 us` (10,000 tasks) and `1 us` (4,000 tasks) with 1 and 8 concurrent producers and 8 workers, measuring true end-to-end completion latency.
- **(c) Nested fork-join fan-out**: 64 parent tasks each spawning 64 child tasks (`1 us` work) on 8 workers.
- **(d) Repeating static DAG execution**: 16-stage diamond chain (4 parallel branches per stage) repeated 20 times comparing `thread_system::dag_scheduler` (with `reset()` + rebuild per iteration) vs `Taskflow` (`tf::Taskflow` reuse) vs `oneTBB` (`tbb::flow::graph` reuse).

### `queue_comparison_benchmark`
- Compares `job_queue`, `detail::lockfree_job_queue`, `adaptive_job_queue` (`accuracy_first` / `performance_first`), and `moodycamel::ConcurrentQueue` across 1, 4, 8, and 16 threads.
- Evaluates both **pointer-cycling** (zero allocation in timed loop) and **allocation-inclusive** (`std::make_unique<callback_job>` + dequeue/destroy per iteration) modes, with an explicit **Semantics** column distinguishing Strict FIFO vs Segment-order vs Per-producer FIFO.
