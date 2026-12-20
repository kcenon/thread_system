---
doc_id: "THR-GUID-010"
doc_title: "Queue Selection Guide"
doc_version: "1.1.0"
doc_date: "2026-12-20"
doc_status: "Released"
project: "thread_system"
category: "GUID"
---

# Queue Selection Guide

> **SSOT**: This document is the single source of truth for **Queue Selection Guide**.

> **Language:** **English** <!-- TODO: target file does not exist --> | [한국어](QUEUE_SELECTION_GUIDE.kr.md)

This guide helps you choose the right queue implementation for your use case.

---

## Simplified Queue API (v1.0)

Following Kent Beck's Simple Design principle, we've reduced **8 queue implementations to 2 public types**:

| Queue Type | Use Case | Key Feature |
|------------|----------|-------------|
| **adaptive_job_queue** (Recommended) | Most use cases | Auto-optimizing, best of both worlds |
| **job_queue** | Blocking wait required | Mutex-based, exact size tracking |

> **Note**: `bounded_job_queue` functionality is now integrated into `job_queue` via optional `max_size` parameter.
> Internal implementations (`lockfree_job_queue`, `concurrent_queue`) are in `detail::` namespace.

---

## Quick Decision Tree

```
Do you need BLOCKING dequeue with condition variable wait?
├─ YES → Use job_queue
│        (Optional: pass max_size for bounded behavior)
│
└─ NO → Use adaptive_job_queue (RECOMMENDED)
        - Auto-switches between mutex and lock-free modes
        - Use policy::performance_first for maximum throughput
        - Use policy::accuracy_first for exact size tracking
```

---

## Queue Implementations

### job_queue (Standard)

The default mutex-based FIFO queue. Best for most use cases.

**Characteristics:**
- Exact `size()` and `empty()` operations
- Supports batch enqueue/dequeue
- Supports blocking wait with `dequeue()` and bounded timeout `dequeue_wait_for()`
- Thread-safe with mutex protection
- Throughput (`queue_contention_benchmark`, Xeon 6975P-C): **66.78M pairs/s** (1T) / **3.81M–4.21M pairs/s** (4T–16T)

**Use When:**
- You need accurate monitoring metrics
- You need backpressure based on queue size
- You need batch operations
- Moderate throughput is sufficient
- You're unsure which queue to use

**Example:**
```cpp
auto queue = std::make_shared<job_queue>();
queue->enqueue(std::make_unique<my_job>());
auto exact_size = queue->size();  // Always exact
```

---

### lockfree_job_queue (Internal - use adaptive_job_queue instead)

> **Note**: `lockfree_job_queue` is now an internal implementation in `detail::` namespace.
> Use `adaptive_job_queue` with `policy::performance_first` for maximum throughput.

Lock-free MPMC queue using a 256-slot cache-line-permuted Segmented FAAArrayQueue with a 16-way sharded `segment_pool` and safe hazard pointers.

**Characteristics:**
- **~2.9–3.1x faster than `job_queue`** under 4T–16T contention (`11.20M–12.87M pairs/s` vs `3.81M–4.21M pairs/s` on Xeon 6975P-C)
- Approximate `size()` (striped signed counters)
- Non-atomic `empty()` (state may change after call)
- Lock-free enqueue and dequeue (bounded retry with strict `queue_busy` ownership preservation)
- No blocking wait support

**Recommended Usage:**
```cpp
// Use adaptive_job_queue with performance_first policy
auto queue = std::make_unique<adaptive_job_queue>(
    adaptive_job_queue::policy::performance_first);
queue->enqueue(std::make_unique<my_job>());

// Use try_dequeue pattern (non-blocking)
while (running) {
    auto result = queue->dequeue();
    if (result.is_ok()) {
        auto& job = result.value();
        job->do_work();
    }
}
```

---

### adaptive_job_queue (RECOMMENDED)

Adaptive queue that automatically switches between mutex and lock-free modes.
**This is the recommended default choice for most applications.**

**Characteristics:**
- Wraps both job_queue and lockfree_job_queue internally
- Automatic or manual mode switching
- RAII guard for temporary accuracy mode
- Statistics tracking for mode usage
- Policy-based behavior (accuracy, performance, balanced, manual)
- Template `enqueue<T>()` for type-safe job submission

**Use When:**
- You want automatic optimization (most use cases)
- Workload varies between accuracy-critical and throughput-critical phases
- You need temporary accuracy sometimes
- You're unsure which implementation to choose
- You need maximum throughput (use `policy::performance_first`)

**Example:**
```cpp
auto queue = std::make_unique<adaptive_job_queue>(
    adaptive_job_queue::policy::balanced);

// Normal usage
queue->enqueue(std::make_unique<my_job>());

// Temporarily require accuracy for backpressure check
{
    auto guard = queue->require_accuracy();
    if (queue->size() > 1000) {
        apply_backpressure();
    }
}
// After scope, may revert to lock-free mode

// Check statistics
auto stats = queue->get_stats();
std::cout << "Mode switches: " << stats.mode_switches << "\n";
```

---

## Comparison Table

| Feature | job_queue | lockfree_job_queue | adaptive_job_queue |
|---------|-----------|--------------------|--------------------|
| **Throughput (Xeon 6975P-C)** | 66.78M/s (1T), 3.81–4.21M/s (4–16T) | 20.00M/s (1T), 11.20–12.87M/s (4–16T) | Up to 13.08–14.29M/s (4–16T lock-free) |
| **size() accuracy** | Exact | Approximate | Mode-dependent |
| **empty() atomic** | Yes | No | Mode-dependent |
| **Batch operations** | Yes | No | Mode-dependent |
| **Blocking wait** | Yes | No (spin) | Mode-dependent |
| **Lock-free** | No | Yes | Mode-dependent |
| **Memory overhead** | Low | ~256B/thread | Moderate |
| **Contention scaling** | Moderate | Excellent | Auto-tuned |

---

## Performance Characteristics

### Throughput by Contention Level (`queue_contention_benchmark`, Xeon 6975P-C)

| Contention | job_queue | lockfree_job_queue | adaptive_job_queue (lock-free) | Winner |
|------------|-----------|--------------------|--------------------------------|--------|
| Low (1 thread) | **14.97 ns** (`66.78M/s`) | 49.99 ns (`20.00M/s`) | 92.85 ns (`10.77M/s`) | `job_queue` |
| Medium (4 threads) | 839.50 ns (`3.81M/s`) | 352.64 ns (`11.20M/s`) | **295.62 ns** (`13.47M/s`) | Lock-free / Adaptive |
| High (8 threads) | 951.10 ns (`4.21M/s`) | 354.97 ns (`12.35M/s`) | **314.45 ns** (`13.08M/s`) | Lock-free / Adaptive |
| Extreme (16 threads) | 966.57 ns (`4.15M/s`) | 357.41 ns (`12.87M/s`) | **313.35 ns** (`14.29M/s`) | Lock-free / Adaptive |

### When Lock-Free Excels

- 4+ concurrent producers/consumers
- High contention scenarios
- Latency-sensitive non-blocking applications
- Real-time systems

### When Mutex Excels

- Low contention scenarios
- Accuracy-critical operations
- Batch processing
- Simpler debugging

---

## Queue Factory

Use `queue_factory` for convenient queue creation.

> **See also:** [`examples/queue_factory_sample/`](../../examples/queue_factory_sample/) for a complete working example.

### Direct Creation

```cpp
#include <kcenon/thread/queue/queue_factory.h>

// Recommended: Create adaptive queue (auto-optimizing)
auto adaptive = queue_factory::create_adaptive_queue();

// When blocking wait is essential
auto standard = queue_factory::create_standard_queue();

// With size limit (bounded queue merged into job_queue)
auto bounded = std::make_shared<job_queue>(/*max_size=*/1000);

// For maximum throughput
auto performance = queue_factory::create_adaptive_queue(
    adaptive_job_queue::policy::performance_first);
```

### Requirements-Based Creation

```cpp
queue_factory::requirements reqs;
reqs.need_exact_size = true;
reqs.need_batch_operations = true;
auto queue = queue_factory::create_for_requirements(reqs);
// Returns job_queue
```

### Environment-Optimized Creation

```cpp
// Automatically selects based on:
// - CPU architecture (x86 vs ARM)
// - Number of CPU cores
// - Memory model strength
auto optimal = queue_factory::create_optimal();
```

---

## Compile-Time Selection

For zero-runtime-overhead queue selection:

```cpp
#include <kcenon/thread/queue/queue_factory.h>

// Type aliases
accurate_queue_t accurate;   // job_queue
fast_queue_t fast;           // adaptive_job_queue (performance mode)
balanced_queue_t balanced;   // adaptive_job_queue (balanced mode)

// Template-based selection
queue_t<true, false> q1;     // Need exact size → job_queue
queue_t<false, true> q2;     // Prefer lock-free → adaptive_job_queue
queue_t<false, false> q3;    // Balanced → adaptive_job_queue
```

---

## Adaptive Queue Policies

### accuracy_first

Always uses mutex mode. Use when accuracy is paramount.

```cpp
auto queue = std::make_unique<adaptive_job_queue>(
    adaptive_job_queue::policy::accuracy_first);
// Always exact size() and atomic empty()
```

### performance_first

Always uses lock-free mode. Use when throughput is paramount.

```cpp
auto queue = std::make_unique<adaptive_job_queue>(
    adaptive_job_queue::policy::performance_first);
// Maximum throughput, approximate size()
```

### balanced (Default)

Automatically switches based on workload analysis.

```cpp
auto queue = std::make_unique<adaptive_job_queue>(
    adaptive_job_queue::policy::balanced);
// Auto-optimizes based on usage patterns
```

### manual

User controls mode switching explicitly.

```cpp
auto queue = std::make_unique<adaptive_job_queue>(
    adaptive_job_queue::policy::manual);

queue->switch_mode(adaptive_job_queue::mode::lock_free);
// ... high-throughput phase ...

queue->switch_mode(adaptive_job_queue::mode::mutex);
// ... accuracy-critical phase ...
```

---

## Capability Introspection

Check queue capabilities at runtime:

```cpp
#include <kcenon/thread/interfaces/queue_capabilities_interface.h>

void process_queue(scheduler_interface* queue) {
    // Check if queue supports capability queries
    if (auto* cap = dynamic_cast<queue_capabilities_interface*>(queue)) {
        auto caps = cap->get_capabilities();

        if (caps.exact_size) {
            // Safe to use size() for decisions
            if (queue->size() > threshold) {
                apply_backpressure();
            }
        }

        if (caps.lock_free) {
            // Adjust polling strategy
            use_spin_wait();
        }

        if (caps.supports_batch) {
            // Use batch operations for efficiency
            queue->enqueue_batch(jobs);
        }
    }
}
```

---

## Best Practices

### 1. Start with adaptive_job_queue

When in doubt, use `adaptive_job_queue`. It auto-optimizes based on workload and provides
the best of both worlds. Use `job_queue` only when you specifically need blocking wait.

### 2. Profile Before Optimizing

Don't prematurely use `policy::performance_first`. Profile your actual workload to confirm
contention is a bottleneck. The default `balanced` policy is often sufficient.

### 3. Use Capability Checking for Generic Code

When writing libraries or frameworks that accept any queue type:

```cpp
template<typename Queue>
void process(Queue& queue) {
    if constexpr (requires { queue.has_exact_size(); }) {
        if (queue.has_exact_size()) {
            // Use size-based logic
        }
    }
}
```

### 4. Consider adaptive_job_queue for Variable Workloads

If your application has phases with different characteristics (initialization, steady-state, shutdown), `adaptive_job_queue` can optimize automatically.

### 5. Use accuracy_guard for Critical Sections

When you temporarily need exact size in an otherwise high-throughput path:

```cpp
auto queue = std::make_unique<adaptive_job_queue>();

// Normal high-throughput operation
queue->enqueue(job);

// Critical section needing exact count
{
    auto guard = queue->require_accuracy();
    if (queue->size() >= max_size) {
        reject_new_work();
    }
}
// Back to high-throughput mode
```

---

## Troubleshooting

### Q: My lock-free queue shows inconsistent size

**Expected behavior.** Lock-free queues provide approximate size due to concurrent modifications. Use `job_queue` if exact size is required.

### Q: Performance didn't improve with lock-free queue

Check your contention level. Lock-free queues shine under high contention (8+ threads). Under low contention, mutex-based queues may actually be faster.

### Q: adaptive_job_queue keeps switching modes

This might indicate a workload with varied characteristics. Consider using `manual` policy with explicit mode control, or adjust your workload pattern.

---

*Last Updated: 2026-01-02*
