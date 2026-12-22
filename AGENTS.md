# thread_system

## Overview

Modern C++20 multithreading framework providing thread pool, job queue, and concurrent
programming abstractions. Offers high-performance lock-free primitives behind an intuitive,
type-safe API following Kent Beck's Simple Design principle.

## Architecture

```
include/kcenon/thread/
  core/          - thread_pool, thread_worker, job, job_queue, cancellation_token,
                   hazard_pointer, sync_primitives, error_handling (~42 headers)
  queue/         - adaptive_job_queue, queue_factory (2 public queue types)
  lockfree/      - lockfree_job_queue, work_stealing_deque (internal)
  dag/           - DAG scheduler (dag_job, dag_scheduler, dag_config)
  stealing/      - NUMA-aware work stealing (7 headers)
  scaling/       - Autoscaler, autoscaling_policy
  diagnostics/   - thread_pool_diagnostics, health_status, bottleneck_report
  metrics/       - enhanced_metrics, latency_histogram, sliding_window_counter
  policies/      - sync_policies, overflow_policies, policy_queue
  pool_policies/ - autoscaling, circuit_breaker, work_stealing pool policies
  adapters/      - common_executor_adapter, job_queue_adapter
  concepts/      - C++20 concepts for thread domain
```

Key abstractions:
- `thread_pool` — Multi-worker pool on a mutex-based `job_queue` with a future-based `submit()` API
- `typed_thread_pool` — Priority-based scheduling with job type routing and aging
- `adaptive_job_queue` — Standalone queue that switches between mutex and lock-free modes; not used by `thread_pool`
- `job_queue` — Mutex-based FIFO with optional bounded size
- `hazard_pointer` / `safe_hazard_pointer` — Lock-free memory reclamation
- `cancellation_token` — Cooperative cancellation with hierarchy support
- `dag_scheduler` — Dependency-based job scheduling

## Build & Test

```bash
# Build scripts
./scripts/dependency.sh && ./scripts/build.sh

# CMake presets
cmake --preset debug && cmake --build --preset debug
cd build-debug && ctest --output-on-failure

# Manual CMake
cmake -B build -G Ninja -DBUILD_WITH_COMMON_SYSTEM=ON && cmake --build build
```

Key CMake options:
- `BUILD_WITH_COMMON_SYSTEM` / `KCENON_WITH_COMMON_SYSTEM` (ON) — Required `common_system` integration
- `BUILD_TESTING` (ON via CTest/presets) — Unit tests (Google Test 1.17.0)
- `THREAD_BUILD_INTEGRATION_TESTS` (ON) — Integration tests
- `THREAD_ENABLE_WORK_STEALING` (OFF) — NUMA-aware work stealing
- `THREAD_BUILD_MODULES` (OFF) — C++20 modules (CMake 3.28+)
- `KCENON_WITH_LOGGER_SYSTEM` (OFF) — Deprecated optional `logger_system` integration

Presets: `default`, `debug`, `release`, `core-debug`, `core-release`, `asan`, `tsan`, `ubsan`, `ci`, `vcpkg`

Targets: static library `thread_system` (exported as `thread_system::thread_system`), with aliases `utilities`, `thread_base`, `interfaces`, `thread_pool`, `typed_thread_pool`, `lockfree`, and `service_container`.

CI: Multi-platform (Ubuntu GCC/Clang, macOS, Windows MSVC), coverage, static analysis,
sanitizers, stress tests, benchmarks, Valgrind (Linux), CVE scan.

## Key Patterns

- **Thread pool** — Workers enqueued via `enqueue_batch()`, lifecycle: `start()` -> `submit()` / `enqueue()` -> `stop()`
- **Queue strategies** — 2 public types: `adaptive_job_queue` (auto mutex/lockfree), `job_queue` (mutex FIFO)
- **Priority scheduling** — `typed_thread_pool` with `job_types` enum routing and priority aging
- **Hazard pointers** — `safe_hazard_pointer` (2 slots per thread-local record, `seq_cst` protect/validate/scan contract, 32-way retired stripes)
- **Lock-free queue** — 256-slot cache-line-permuted segmented FAAArrayQueue + 16-way sharded `segment_pool` (`detail::lockfree_job_queue`, `#822`) with Safe Hazard Pointer memory reclamation
- **DAG scheduling** — Dependency graph-based job execution with `dag_job_builder`
- **Results** — Public APIs return `common::Result<T>` / `common::VoidResult`; the `thread::result<T>` / `thread::result_void` wrappers were removed

## Ecosystem Position

**Tier 1** — Core Services layer, depends only on common_system (Tier 0).

| Downstream | Dependency Type |
|------------|----------------|
| logger_system | Optional (async logging) |
| monitoring_system | Required |
| network_system | Required |
| database_system | Optional |

## Dependencies

**Required**: kcenon-common-system
**External**: simdutf 5.2.5 (Unicode conversion)
**Dev/test**: Google Test 1.17.0, Google Benchmark 1.9.5, spdlog 1.15.3 (benchmark comparison)

## Known Constraints

- C++20 required; **higher compiler baseline**: GCC 13+, Clang 17+, MSVC 19.30+ (2022+), AppleClang 12+ with `std::format` support
- C++20 modules experimental (CMake 3.28+, Clang 16+/GCC 14+)
- ARMv7 and RISC-V untested; UWP/Xbox unsupported
- Legacy `thread::result<T>` / `thread::result_void` / `thread::error` were removed; use `common::Result<T>` / `common::VoidResult` / `common::error_info`
- Work-stealing scheduler OFF by default (experimental)
- `thread_pool` workers run on `job_queue` only: a pool built with a `policy_queue` adapter (`make_standard_queue_adapter()`, `make_lockfree_queue_adapter()`) rejects workers, so pool workers cannot run on a lock-free queue yet

## Documentation & Branching Conventions

- **Diagrams**: Active Markdown docs use declarative Light/Dark SVG pairs under `docs/assets/diagrams/`. Do not embed Mermaid blocks in active docs.
- **Doc checks**: Run `python3 scripts/readme_lint.py README.md README.kr.md` and `common_system` `diagram-gen lint` / `doc_audit`.
- **Branching**: Feature PRs squash-merge into `develop`; `develop` promotes to `main` via merge commit (`gh pr merge --merge`). Never direct-push to `main` or `develop`.
