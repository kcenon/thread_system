---
doc_id: "THR-ARCH-012"
doc_title: "Thread System - Architecture Details"
doc_version: "2.0.0"
doc_date: "2026-12-20"
doc_status: "Released"
project: "thread_system"
category: "ARCH"
---

# Thread System - Architecture Details

> **SSOT**: This document is the single source of truth for **Thread System - Architecture Details** (component deep-dives).

> **See also**: [Architecture Overview](ARCHITECTURE_OVERVIEW.md) for high-level system architecture diagrams.

## 4. Queue Capabilities Architecture

This diagram shows the interface hierarchy for queue implementations after Phase 1-5 enhancements.

```
┌─────────────────────────────────────────────────────────────────┐
│                Queue Architecture (v2.0)                         │
│                                                                  │
│  ┌─────────────────────────────────────────────────────────────┐│
│  │            scheduler_interface (UNCHANGED)                  ││
│  │  + schedule(job) -> result_void                             ││
│  │  + get_next_job() -> result<unique_ptr<job>>                ││
│  │  + has_pending() -> bool                                    ││
│  └────────────────────────────┬────────────────────────────────┘│
│                               │                                  │
│  ┌────────────────────────────┴────────────────────────────────┐│
│  │         queue_capabilities_interface (NEW - MIXIN)          ││
│  │  + get_capabilities() -> queue_capabilities                 ││
│  │  + has_exact_size() / has_atomic_empty() / is_lock_free()   ││
│  │  + supports_batch() / supports_blocking_wait()              ││
│  └────────────────────────────┬────────────────────────────────┘│
│                               │                                  │
│          ┌────────────────────┼────────────────────┐            │
│          │                    │                    │            │
│          ▼                    ▼                    ▼            │
│  ┌─────────────┐      ┌─────────────┐      ┌─────────────┐     │
│  │  job_queue  │      │  lockfree_  │      │  adaptive_  │     │
│  │ (UNCHANGED) │      │  job_queue  │      │  job_queue  │     │
│  │             │      │ (EXTENDED)  │      │   (NEW)     │     │
│  ├─────────────┤      ├─────────────┤      ├─────────────┤     │
│  │ exact_size  │      │ lock_free   │      │ auto-tune   │     │
│  │ wait-for:yes│      │ 256-slot seg│      │ best-of-both│     │
│  │ batch: yes  │      │ batch: no   │      │ policy-based│     │
│  │ blocking:yes│      │ blocking:no │      │ RAII guard  │     │
│  └─────────────┘      └─────────────┘      └─────────────┘     │
│                                                                  │
│  ┌─────────────────────────────────────────────────────────────┐│
│  │             queue_factory (NEW - OPTIONAL)                  ││
│  │  + create_standard_queue() -> shared_ptr<job_queue>         ││
│  │  + create_lockfree_queue() -> unique_ptr<lockfree_job_queue>││
│  │  + create_adaptive_queue() -> unique_ptr<adaptive_job_queue>││
│  │  + create_for_requirements(reqs) -> unique_ptr<scheduler>   ││
│  │  + create_optimal() -> unique_ptr<scheduler_interface>      ││
│  └─────────────────────────────────────────────────────────────┘│
│                                                                  │
│  ┌─────────────────────────────────────────────────────────────┐│
│  │          Compile-Time Type Selection (NEW)                  ││
│  │                                                             ││
│  │  queue_t<true, false>   → job_queue (exact size)            ││
│  │  queue_t<false, true>   → lockfree_job_queue (fast)         ││
│  │  queue_t<false, false>  → adaptive_job_queue (balanced)     ││
│  │                                                             ││
│  │  Type Aliases:                                              ││
│  │  - accurate_queue_t = queue_t<true, false>                  ││
│  │  - fast_queue_t = queue_t<false, true>                      ││
│  │  - balanced_queue_t = queue_t<false, false>                 ││
│  └─────────────────────────────────────────────────────────────┘│
│                                                                  │
└─────────────────────────────────────────────────────────────────┘
```

**Key Points:**
- All existing queue classes remain backward compatible
- `queue_capabilities_interface` is a mixin (additive inheritance)
- `queue_factory` is optional utility for convenient queue creation
- Compile-time selection provides zero runtime overhead

## 5. Queue Implementation Strategy Comparison

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./assets/diagrams/queue-strategies-mpmc-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="./assets/diagrams/queue-strategies-mpmc.svg">
  <img src="./assets/diagrams/queue-strategies-mpmc.svg" alt="Queue implementation strategies and 256-slot segmented MPMC engine">
</picture>

## 6. Type-Based Thread Pool Architecture

```
┌─────────────────────────────────────────────────────────────────┐
│            TYPED THREAD POOL (Type-Routed Scheduling)           │
├─────────────────────────────────────────────────────────────────┤
│                                                                 │
│  APPLICATION LAYER                                              │
│  ┌──────────────────────┐  ┌──────────────────────┐             │
│  │ enqueue(RealTime job)│  │ enqueue(Batch job)   │             │
│  └──────────┬───────────┘  └──────────┬───────────┘             │
│             │                         │                        │
│    ┌────────▼─────────────────────────▼────────┐               │
│    │   TYPE-BASED JOB DISPATCH                 │               │
│    │   (Enqueue-time decision)                 │               │
│    └────┬─────────────┬───────────┬─────────┘               │
│         │             │           │                        │
│    ┌────▼────┐   ┌────▼────┐  ┌──▼────┐                   │
│    │RealTime │   │  Normal │  │Background               │
│    │Queue    │   │  Queue  │  │Queue   │                   │
│    │(FIFO)   │   │ (FIFO)  │  │(FIFO)  │                   │
│    └────┬────┘   └────┬────┘  └──┬────┘                   │
│         │             │          │                        │
│    ┌────▼─────────────▼──────────▼────┐                  │
│    │     WORKER ASSIGNMENT             │                  │
│    │  (Type-Aware Pool Partitioning)   │                  │
│    └────┬─────────────┬────────────────┘                  │
│         │             │         │                         │
│    ┌────▼────┐   ┌────▼────┐  ┌──▼────────┐              │
│    │Workers  │   │Workers  │  │Workers    │              │
│    │Set A    │   │Set B    │  │Set C      │              │
│    │(R.Time) │   │(Normal) │  │(Background               │
│    │         │   │         │  │)          │              │
│    │ ┌─────┐ │   │ ┌─────┐ │  │ ┌──────┐  │              │
│    │ │W₁   │ │   │ │W₄   │ │  │ │W₇    │  │              │
│    │ └─────┘ │   │ └─────┘ │  │ └──────┘  │              │
│    │ ┌─────┐ │   │ ┌─────┐ │  │ ┌──────┐  │              │
│    │ │W₂   │ │   │ │W₅   │ │  │ │W₈    │  │              │
│    │ └─────┘ │   │ └─────┘ │  │ └──────┘  │              │
│    │ ┌─────┐ │   │ ┌─────┐ │  │ ┌──────┐  │              │
│    │ │W₃   │ │   │ │W₆   │ │  │ │W₉    │  │              │
│    │ └─────┘ │   │ └─────┘ │  │ └──────┘  │              │
│    │         │   │         │  │           │              │
│    └─────────┘   └─────────┘  └───────────┘              │
│                                                            │
│  BENEFITS:                                               │
│  ✅ Type-accuracy >99% under all conditions              │
│  ✅ Per-type FIFO ordering preserved                     │
│  ✅ Optimal resource allocation                          │
│  ✅ Priority-aware scheduling                            │
│                                                            │
└─────────────────────────────────────────────────────────────┘
```

## 7. Hazard Pointer Memory Reclamation Flow

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./assets/diagrams/hazard-pointer-reclamation-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="./assets/diagrams/hazard-pointer-reclamation.svg">
  <img src="./assets/diagrams/hazard-pointer-reclamation.svg" alt="Safe hazard pointer memory reclamation flow">
</picture>

## 8. Cancellation Token Hierarchy

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./assets/diagrams/cancellation-hierarchy-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="./assets/diagrams/cancellation-hierarchy.svg">
  <img src="./assets/diagrams/cancellation-hierarchy.svg" alt="Cooperative cancellation token hierarchy and weak_ptr propagation">
</picture>

## 9. Error Handling Flow

```
┌──────────────────────────────────────────────────────────────────┐
│              RESULT<T> ERROR HANDLING PATTERN                    │
├──────────────────────────────────────────────────────────────────┤
│                                                                  │
│  OPERATION WITH ERROR HANDLING:                                │
│  ┌─────────────────────────────────────────────────────────┐   │
│  │ result<int> compute_with_error() {                      │   │
│  │   // Try operation                                       │   │
│  │   if (invalid_input) {                                  │   │
│  │     return error{                                       │   │
│  │       error_code::invalid_argument,                     │   │
│  │       "Input value out of range"                        │   │
│  │     };                                                  │   │
│  │   }                                                     │   │
│  │                                                          │   │
│  │   // Success                                            │   │
│  │   return result<int>(42);                              │   │
│  │ }                                                       │   │
│  └─────────────────────────────────────────────────────────┘   │
│                                                                  │
│  CONSUMING THE RESULT:                                         │
│  ┌─────────────────────────────────────────────────────────┐   │
│  │ auto result = compute_with_error();                     │   │
│  │                                                          │   │
│  │ if (result.is_success()) {                              │   │
│  │   int value = result.value();  // Use value            │   │
│  │ } else {                                                │   │
│  │   auto err = result.error_value();                      │   │
│  │   handle_error(err);            // Handle error        │   │
│  │ }                                                       │   │
│  └─────────────────────────────────────────────────────────┘   │
│                                                                  │
│  MONADIC OPERATIONS (Chaining):                               │
│  ┌─────────────────────────────────────────────────────────┐   │
│  │ // map: Transform value if success                      │   │
│  │ auto squared = result                                  │   │
│  │   .map([](int x) { return x * x; })  // 42*42=1764     │   │
│  │   .map([](int x) { return x + 1; }); // 1765           │   │
│  │                                                          │   │
│  │ // and_then: Chain dependent operations                │   │
│  │ auto chained = parse_input()                           │   │
│  │   .and_then([](auto val) {                             │   │
│  │     return validate(val);  // result<T>                │   │
│  │   })                                                    │   │
│  │   .and_then([](auto val) {                             │   │
│  │     return process(val);   // result<T>                │   │
│  │   });                                                  │   │
│  │                                                          │   │
│  │ // unwrap: Extract value or throw on error            │   │
│  │ int value = result.unwrap();  // Throws if error       │   │
│  │                                                          │   │
│  └─────────────────────────────────────────────────────────┘   │
│                                                                  │
│  ERROR CODE HIERARCHY:                                         │
│  ┌─────────────────────────────────────────────────────────┐   │
│  │ enum class error_code {                                 │   │
│  │   success = 0,                                          │   │
│  │   unknown_error,                                        │   │
│  │   operation_canceled,                                   │   │
│  │   operation_timeout,                                    │   │
│  │                                                          │   │
│  │   thread_already_running = 100,    // Thread (100+)     │   │
│  │   thread_not_running,                                   │   │
│  │   thread_start_failure,                                 │   │
│  │   thread_join_failure,                                  │   │
│  │                                                          │   │
│  │   queue_full = 200,                // Queue (200+)      │   │
│  │   queue_empty,                                          │   │
│  │   queue_stopped,                                        │   │
│  │                                                          │   │
│  │   job_creation_failed = 300,       // Job (300+)        │   │
│  │   job_execution_failed,                                 │   │
│  │   job_invalid,                                          │   │
│  │                                                          │   │
│  │   resource_allocation_failed = 400, // Resource (400+)  │   │
│  │   resource_limit_reached,                               │   │
│  │                                                          │   │
│  │   mutex_error = 500,               // Sync (500+)       │   │
│  │   deadlock_detected,                                    │   │
│  │   condition_variable_error,                             │   │
│  │                                                          │   │
│  │   io_error = 600,                  // IO (600+)         │   │
│  │   ...                                                   │   │
│  │ };                                                      │   │
│  └─────────────────────────────────────────────────────────┘   │
│                                                                  │
│  BENEFITS:                                                     │
│  ✅ No exceptions in critical paths                           │
│  ✅ Type-safe error information                               │
│  ✅ Explicit error handling                                   │
│  ✅ Composable & chainable operations                         │
│  ✅ Clear error propagation paths                             │
│                                                                  │
└──────────────────────────────────────────────────────────────────┘
```

---

*Last Updated: 2025-12-04*
*Visual diagrams for Thread System architecture and key mechanisms*
