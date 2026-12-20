---
doc_id: "THR-ARCH-002"
doc_title: "thread_system Architecture"
doc_version: "2.0.0"
doc_date: "2026-12-20"
doc_status: "Released"
project: "thread_system"
category: "ARCH"
---

# thread_system Architecture

> **SSOT**: This document is the single source of truth for **thread_system Architecture**.

> **Language:** **English** | [한국어](ARCHITECTURE.kr.md)

## Table of Contents

1. [Overview](#overview)
2. [System Structure](#system-structure)
3. [Core Components](#core-components)
4. [Concurrency Model](#concurrency-model)
5. [Design Principles](#design-principles)
6. [Performance Optimization](#performance-optimization)

---

## Overview

> **Cross-reference**:
> [API Reference](./API_REFERENCE.md) — Thread pool, job queue, and DAG scheduler APIs
> [Benchmarks](./BENCHMARKS.md) — Performance measurements and scalability data
> [Autoscaler Guide](./AUTOSCALER_GUIDE.md) — Dynamic thread pool scaling configuration

> **Ecosystem reference**:
> [common_system API](https://github.com/kcenon/common_system/blob/main/docs/API_REFERENCE.md) — IExecutor interface implemented by thread_pool
> [common_system Architecture](https://github.com/kcenon/common_system/blob/main/docs/ARCHITECTURE.md) — Foundation layer architecture

### Purpose

thread_system is a modern C++ thread management library designed for high-performance multithreaded application development.

### Design Goals

- **Performance**: Top-tier throughput using lock-free algorithms
- **Scalability**: Linear scaling up to tens or hundreds of cores
- **Usability**: Intuitive and type-safe API
- **Stability**: Comprehensive error handling and recovery mechanisms

---

## System Structure

### Layer Structure

```
thread_system/
├── include/kcenon/thread/          # Public & internal headers
│   ├── thread_pool.h               # Umbrella header for standard thread_pool
│   ├── typed_thread_pool.h         # Umbrella header for typed_thread_pool
│   ├── forward.h                   # Forward declarations
│   ├── core/                       # thread_base, thread_pool, job, job_queue,
│   │                               # safe_hazard_pointer, cancellation_token,
│   │                               # sync_primitives, service_registry
│   ├── queue/                      # adaptive_job_queue, queue_factory
│   ├── lockfree/                   # lockfree_job_queue (internal segmented MPMC),
│   │                               # work_stealing_deque
│   ├── concurrent/                 # detail::concurrent_queue
│   ├── interfaces/                 # scheduler_interface, queue_capabilities_interface,
│   │                               # thread_context, service_container
│   ├── adapters/                   # common_executor_adapter, job_queue_adapter
│   ├── dag/                        # dag_job, dag_job_builder, dag_scheduler, dag_config
│   ├── stealing/                   # numa_topology, numa_work_stealer, backoff, affinity
│   ├── scaling/                    # autoscaler, autoscaling_policy, scaling_metrics
│   ├── diagnostics/                # thread_pool_diagnostics, health_status, bottleneck
│   ├── metrics/                    # enhanced_metrics, latency_histogram, counters
│   ├── policies/                   # sync/bound/overflow policies, policy_queue
│   ├── pool_policies/              # autoscaling, circuit_breaker, work_stealing policies
│   ├── resilience/                 # protected_job
│   ├── di/                         # common::di service_registration
│   ├── concepts/                   # C++20 thread domain concepts
│   └── utils/                      # convert_string, span, formatter, when_helpers
└── src/                            # Compiled library & C++20 modules
    ├── core/                       # job_queue, thread_base, cancellation, hazard_pointer
    ├── impl/                       # thread_pool, thread_worker, typed_pool implementations
    ├── lockfree/                   # 256-slot segmented FAAArrayQueue + segment_pool
    ├── queue/                      # adaptive_job_queue, queue_factory
    ├── dag/                        # DAG scheduler implementation
    ├── stealing/                   # NUMA topology & work stealer implementation
    ├── scaling/                    # Autoscaler background monitor
    ├── diagnostics/                # Diagnostics & bottleneck detector
    ├── metrics/                    # Histogram & sliding-window backends
    ├── pool_policies/              # Pool policy adapters
    ├── resilience/                 # protected_job implementation
    ├── modules/                    # Optional C++20 module units (thread/core/queue.cppm)
    └── utils/                      # String conversion helpers
```

### Dependency Diagram

```
thread_system (Tier 1)
    │
    ├─ common_system (Tier 0: Result<T>, VoidResult, IExecutor, service_container)
    ├─ simdutf 5.2.5 (Unicode transcoding)
    └─ C++20 Standard Library (std::format, jthread, atomic, condition_variable)
```

---

## Core Components

### 1. thread_base

**Role**: Base abstraction for all thread classes

**Key Classes**:
- `thread_base`: Thread lifecycle management

**Responsibilities**:
- Thread start/stop
- State monitoring
- Condition wait mechanism
- C++20 jthread support

**Design Patterns**:
- Template Method Pattern (lifecycle hooks)
- RAII (automatic cleanup)

---

### 2. thread_pool

**Role**: Task-based thread pool implementation

**Key Classes**:
- `thread_pool`: High-performance task queue

**Features**:
- Work-stealing queue
- Dynamic worker scaling
- Priority-based task execution
- Future/Promise pattern

**Performance (`ubuntu-24.04` CI Post-P0–P3)**:
- Throughput: 3.05M–4.90M jobs/sec (`gbench_thread_pool`, up from 1.54M jobs/s baseline); segmented lock-free MPMC 11.20M–12.87M pairs/s at 4–16 threads
- Latency (P50): 0.27–0.35 μs submission latency (`BM_EmptyJobSubmission/1`: 241–325 ns in 5-round A/B medians)
- Scalability: Near-linear scaling up to hardware concurrency (see [BENCHMARKS.md](BENCHMARKS.md) and [BASELINE.md](performance/BASELINE.md))

---

### 3. typed_thread_pool

**Role**: Type-safe thread pool

**Key Classes**:
- `typed_thread_pool<T>`: Specific type task processing

**Features**:
- Compile-time type safety
- Automatic type deduction
- Custom process function

**Use Cases**:
- Data pipelines
- Event processing
- Stream processing

---

### 4. Queue Implementations

#### `job_queue` (Standard Mutex FIFO)

**Algorithm**: Mutex-guarded `std::deque` with `condition_variable` wait and optional `max_size` bound
**Characteristics**: Exact `size()`, atomic `empty()`, batch enqueue/dequeue (`dequeue_batch_into`), and `dequeue_wait_for()`
**Use Cases**: `thread_pool` worker execution, bounded backpressure, and low-contention workloads (66.78M pairs/s at 1T on Xeon 6975P-C)

#### `detail::lockfree_job_queue` (Internal Segmented MPMC)

**Algorithm**: 256-slot cache-line-permuted segmented FAAArrayQueue + 16-way sharded `segment_pool` + Safe Hazard Pointers (`#822`)
**Performance**: 20.00M pairs/s (1T) and 11.20M–12.87M pairs/s (4T–16T, Intel Xeon 6975P-C)
**Use Cases**: High-contention lock-free MPMC backing store used internally by `adaptive_job_queue`

#### `adaptive_job_queue` (Recommended Public Standalone Queue)

**Algorithm**: Policy-driven dynamic switching (`accuracy_first`, `performance_first`, `balanced`, `manual`) with RAII `require_accuracy()` guard
**Performance**: 13.08M–14.29M pairs/s in `performance_first` mode (4T–16T, Intel Xeon 6975P-C)
**Use Cases**: Variable-load workloads requiring automatic transition between exact mutex tracking and high-contention lock-free throughput

---

### 5. DAG Scheduler

**Role**: Dependency-aware job orchestration

**Key Classes**:
- `dag_job`: Job with dependency tracking and state machine
- `dag_job_builder`: Fluent builder for job construction
- `dag_scheduler`: Topological execution engine with cycle detection

**Architecture**:
```
dag_scheduler
    │
    ├─ Dependency Graph (adjacency list)
    ├─ Topological Sort (execution ordering)
    ├─ State Machine (pending → ready → running → completed/failed)
    └─ thread_pool (parallel execution of ready jobs)
```

**Design Patterns**:
- Builder Pattern (`dag_job_builder`)
- State Machine (atomic job state transitions)
- Observer Pattern (state/error/completion callbacks)
- Strategy Pattern (failure policies: fail_fast, continue_others, retry, fallback)

---

### 6. NUMA-Aware Work Stealing

**Role**: Locality-optimized load balancing

**Key Classes**:
- `numa_topology`: Platform-specific NUMA detection
- `numa_work_stealer`: Victim selection with locality awareness
- `enhanced_work_stealing_config`: Configuration with factory methods

**Architecture**:
```
numa_work_stealer
    │
    ├─ numa_topology (detect node/CPU mapping)
    ├─ Steal Policy Engine (6 strategies)
    ├─ Backoff Strategy (exponential, linear)
    ├─ work_affinity_tracker (locality history)
    └─ work_stealing_stats (atomic counters)
```

**Thread Safety**: All public methods thread-safe; statistics use relaxed atomic ordering for updates, acquire ordering for snapshots

---

### 7. Autoscaling

**Role**: Dynamic worker pool sizing

**Key Classes**:
- `autoscaler`: Monitoring thread with scaling decisions
- `autoscaling_policy`: Threshold-based configuration
- `scaling_metrics_sample`: Point-in-time pool metrics

**Architecture**:
```
autoscaler (monitor thread)
    │
    ├─ Collect Metrics → Aggregate Samples → Make Decision
    ├─ Check Cooldown → Execute Scale → Sleep Interval
    └─ thread_pool (resize target)
```

**Design Principles**:
- Asymmetric scaling (fast up, slow down)
- OR-logic for scale-up (responsive), AND-logic for scale-down (conservative)
- Cooldown periods prevent oscillation

---

### 8. Diagnostics

**Role**: Non-intrusive observability

**Key Classes**:
- `thread_pool_diagnostics`: Central diagnostics API
- `health_status`: Multi-component health assessment
- `bottleneck_report`: Automatic bottleneck detection with recommendations

**Architecture**:
```
thread_pool_diagnostics
    │
    ├─ Health Check (component-level, HTTP status codes)
    ├─ Bottleneck Detection (queue, worker, distribution analysis)
    ├─ Thread Dump (per-worker state snapshots)
    ├─ Event Tracing (listener pattern, event history)
    └─ Export (JSON, Prometheus, human-readable)
```

**Integration Points**: Kubernetes probes, Prometheus scraping, JSON dashboards

---

## Concurrency Model

### Work-Stealing Algorithm

```
Worker Thread Pool
┌──────────┬──────────┬──────────┐
│ Worker 1 │ Worker 2 │ Worker 3 │
│  Queue   │  Queue   │  Queue   │
└────┬─────┴────┬─────┴────┬─────┘
     │          │          │
     │   Steal  │   Steal  │
     └──────────┼──────────┘
                │
           Global Queue
```

**Advantages**:
- Load balancing
- Cache locality
- Reduced contention

### Task Lifecycle

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./assets/diagrams/task-lifecycle-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="./assets/diagrams/task-lifecycle.svg">
  <img src="./assets/diagrams/task-lifecycle.svg" alt="thread_system task lifecycle state machine">
</picture>

---

## Design Principles

### 1. SOLID Principles Application

#### Single Responsibility
```cpp
// Single responsibility
class thread_pool {
    // Only handles thread pool management
};

class adaptive_job_queue {
    // Only handles concurrent adaptive queue management
};
```

#### Open/Closed
```cpp
// Open for extension, closed for modification
template <typename T>
class typed_thread_pool : public thread_base {
    // Extensible with new types
};
```

#### Dependency Inversion
```cpp
// Depend on interfaces
class thread_pool_executor_adapter : public common::interfaces::IExecutor {
    // Depends on interface, not concrete class
};
```

### 2. Lock-Free Programming

**Principles**:
- Atomic operations
- Memory ordering
- ABA problem mitigation

**Implementation**:
```cpp
// Safe memory reuse with Safe Hazard Pointers (seq_cst protect/validate/scan)
class safe_hazard_pointer_record {
    std::array<std::atomic<void*>, 2> hazard_pointers_;
    // ABA prevention and deferred segment_pool reclamation
};
```

### 3. Zero-Cost Abstraction

**Goal**: Zero abstraction cost

**Implementation**:
- Template metaprogramming
- Constexpr functions
- Inline optimization

---

## Performance Optimization

### 1. Cache Optimization

**Techniques**:
- False sharing prevention (cache line padding)
- Data locality improvement
- Prefetching

```cpp
// False sharing prevention
struct alignas(64) WorkerThread {
    std::deque<task> queue;
    char padding[64 - sizeof(std::deque<task>)];
};
```

### 2. Concurrency Optimization

**Strategies**:
- Lock-free algorithm usage
- Fine-grained locking
- Read-write lock utilization

### 3. Memory Allocation

**Strategies**:
- Object pooling
- Custom allocators
- Memory mapping

---

## Scalability

### Horizontal Scaling

**Methods**:
- Increase worker thread count
- Work-stealing for load distribution

**Constraints**:
- Contention at 32+ cores
- NUMA considerations required

### Vertical Scaling

**Methods**:
- Batch processing
- Vectorization
- SIMD utilization

---

## Security Considerations

### Thread Safety

- **All public APIs**: Thread-safe guaranteed
- **Internal implementation**: Lock-free or fine-grained locking

### Exception Safety

- **Strong guarantee**: State recovery on exception
- **No-throw operations**: No exceptions in critical paths

---

## Future Improvements

- [ ] Coroutine support (C++20)
- [ ] Execution policy integration (C++17)
- [x] NUMA-aware scheduling (implemented: `numa_topology`, `numa_work_stealer`)
- [x] DAG-based job scheduling (implemented: `dag_scheduler`, `dag_job_builder`)
- [x] Dynamic autoscaling (implemented: `autoscaler`, `autoscaling_policy`)
- [x] Thread pool diagnostics (implemented: `thread_pool_diagnostics`, health checks, bottleneck detection)
- [ ] GPU task offloading
- [ ] Heterogeneous computing support

---

## Ecosystem Dependencies

`thread_system` sits at **Tier 1** in the 14-repository kcenon ecosystem, providing core threading primitives, DAG scheduling, and lock-free MPMC queues on top of `common_system` (Tier 0).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./assets/diagrams/ecosystem-self-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="./assets/diagrams/ecosystem-self.svg">
  <img src="./assets/diagrams/ecosystem-self.svg" alt="kcenon 14-repository ecosystem topology highlighting thread_system">
</picture>

> **Ecosystem reference**:
> [common_system](https://github.com/kcenon/common_system) — Tier 0: `IExecutor` interface, `Result<T>`
> [logger_system](https://github.com/kcenon/logger_system) — Tier 2: Async logging (optional `thread_system`)
> [monitoring_system](https://github.com/kcenon/monitoring_system) — Tier 3: Metrics collection (requires `thread_system`)
> [network_system](https://github.com/kcenon/network_system) — Tier 4: Zero-Asio transport layer (requires `thread_system`)
> [ECOSYSTEM.md](ECOSYSTEM.md) — Full 14-repository dependency table

---

## References

- [Intel TBB](https://software.intel.com/content/www/us/en/develop/tools/threading-building-blocks.html)
- [Folly](https://github.com/facebook/folly)
- [C++ Concurrency in Action](https://www.manning.com/books/c-plus-plus-concurrency-in-action)

---

**Date**: 2026-12-20
**Version**: 2.0.0
**Author**: kcenon@naver.com
