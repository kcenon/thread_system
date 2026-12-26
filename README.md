[![CI](https://github.com/kcenon/thread_system/actions/workflows/ci.yml/badge.svg)](https://github.com/kcenon/thread_system/actions/workflows/ci.yml)
[![Code Coverage](https://github.com/kcenon/thread_system/actions/workflows/coverage.yml/badge.svg)](https://github.com/kcenon/thread_system/actions/workflows/coverage.yml)
[![Static Analysis](https://github.com/kcenon/thread_system/actions/workflows/static-analysis.yml/badge.svg)](https://github.com/kcenon/thread_system/actions/workflows/static-analysis.yml)
[![Documentation](https://github.com/kcenon/thread_system/actions/workflows/build-Doxygen.yaml/badge.svg)](https://github.com/kcenon/thread_system/actions/workflows/build-Doxygen.yaml)

# Thread System

**Status: active** | **Latest published release:** [v1.0.0](https://github.com/kcenon/thread_system/releases/tag/v1.0.0)

> **Language:** **English** | [한국어](README.kr.md)

## Overview

`thread_system` is a C++20 threading framework in the [kcenon](https://github.com/kcenon) ecosystem providing thread pools, job queues, hazard pointers, and cooperative cancellation. Release tags use `vMAJOR.MINOR.PATCH`; version `2.0.0` is staged in [VERSION](VERSION) (latest published release remains `v1.0.0`, see [docs/RELEASE_METADATA.md](docs/RELEASE_METADATA.md)).

Benchmark suites, methodology, and measured figures are maintained separately in [docs/BENCHMARKS.md](docs/BENCHMARKS.md) and [docs/performance/BASELINE.md](docs/performance/BASELINE.md). CI validation and test metrics live in [docs/PRODUCTION_QUALITY.md](docs/PRODUCTION_QUALITY.md).

## Key Features

- **Thread Pools**: `thread_pool` and `typed_thread_pool` (priority-aware job routing), runtime worker management, and `kcenon::common::Result<T>` / `VoidResult` error handling.
- **Queue Implementations**: Two public queue types — `job_queue` (mutex-backed FIFO with blocking wait, exact `size()`, and optional `max_size`) and `adaptive_job_queue` (switches between mutex and internal 256-slot segmented FAAArrayQueue `detail::lockfree_job_queue` modes). `thread_pool` runs workers on `job_queue`; `adaptive_job_queue` is used standalone (see [Queue Selection Guide](docs/advanced/QUEUE_SELECTION_GUIDE.md)).
- **Concurrency Primitives**: `safe_hazard_pointer` memory reclamation, hierarchical `cancellation_token`, `service_registry`, and worker policies (scheduling, idle behavior, CPU affinity).
- **C++20 Modules (Experimental)**: Optional `kcenon.thread` module target (`THREAD_BUILD_MODULES=ON`, CMake 3.28+, Clang 16+ / GCC 14+ / MSVC 2022 17.4+).

## Getting Started

### Requirements

| Dependency | Version | Required | Notes |
|------------|---------|----------|-------|
| C++20 Compiler | GCC 13+ / Clang 17+ / Apple Clang 12+ / MSVC 19.30+ (2022+) | Yes | `std::format` required; downstream dependents inherit GCC 13+ / Clang 17+ |
| CMake | 3.20+ | Yes | 3.28+ for C++20 modules |
| [common_system](https://github.com/kcenon/common_system) | latest | Yes | Required Tier 0 dependency (`Result<T>`, `IExecutor`, concepts) |

### Installation via vcpkg

Configure the [kcenon vcpkg registry](https://github.com/kcenon/vcpkg-registry) in `vcpkg-configuration.json`, then install:

```bash
vcpkg install kcenon-thread-system
```

In your `CMakeLists.txt`:

```cmake
find_package(thread_system CONFIG REQUIRED)
target_link_libraries(your_target PRIVATE thread_system::thread_system)
```

The source-local overlay in [`vcpkg-ports/kcenon-thread-system/vcpkg.json`](vcpkg-ports/kcenon-thread-system/vcpkg.json) at HEAD declares `1.0.0`, while the published [kcenon vcpkg registry](https://github.com/kcenon/vcpkg-registry) currently provides `0.3.2#3`; use `FetchContent` below or the overlay port to build against `v1.0.0`.

### Building from Source & FetchContent

```bash
git clone https://github.com/kcenon/common_system.git
git clone https://github.com/kcenon/thread_system.git
cd thread_system
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

With `FetchContent` (fetch `common_system` first and set `COMMON_SYSTEM_INCLUDE_DIR`):

```cmake
include(FetchContent)
FetchContent_Declare(
    common_system
    GIT_REPOSITORY https://github.com/kcenon/common_system.git
    GIT_TAG v0.2.0
)
FetchContent_MakeAvailable(common_system)
set(COMMON_SYSTEM_INCLUDE_DIR "${common_system_SOURCE_DIR}/include")

FetchContent_Declare(
    thread_system
    GIT_REPOSITORY https://github.com/kcenon/thread_system.git
    GIT_TAG v1.0.0
)
FetchContent_MakeAvailable(thread_system)
target_link_libraries(your_target PRIVATE thread_system)
```

### Basic Usage Example

```cpp
#include <kcenon/thread/core/thread_pool.h>
#include <kcenon/thread/core/thread_worker.h>

#include <algorithm>
#include <future>
#include <iostream>
#include <memory>
#include <thread>
#include <vector>

using namespace kcenon::thread;

int main() {
    auto pool = std::make_shared<thread_pool>("MyPool");

    std::vector<std::unique_ptr<thread_worker>> workers;
    const unsigned worker_count = std::max(1u, std::thread::hardware_concurrency());
    for (unsigned i = 0; i < worker_count; ++i) {
        workers.push_back(std::make_unique<thread_worker>());
    }
    if (auto r = pool->enqueue_batch(std::move(workers)); r.is_err()) {
        std::cerr << "enqueue_batch failed: " << r.error().message << "\n";
        return 1;
    }
    if (auto r = pool->start(); r.is_err()) {
        std::cerr << "start failed: " << r.error().message << "\n";
        return 1;
    }

    std::vector<std::future<int>> results;
    for (int i = 0; i < 1000; ++i) {
        results.push_back(pool->submit([i] { return i * 2; }));
    }

    long long total = 0;
    for (auto& f : results) {
        total += f.get();
    }
    std::cout << "Sum of results: " << total << "\n";

    if (auto r = pool->stop(); r.is_err()) {
        std::cerr << "stop failed: " << r.error().message << "\n";
        return 1;
    }
    return 0;
}
```

## Build Options

| Option | Default | Description |
|--------|---------|-------------|
| `KCENON_WITH_COMMON_SYSTEM` | `ON` | Required `common_system` integration |
| `KCENON_WITH_LOGGER_SYSTEM` | `OFF` | Optional deprecated `logger_system` integration |
| `THREAD_BUILD_INTEGRATION_TESTS` | `ON` | Build integration tests |
| `THREAD_ENABLE_WORK_STEALING` | `OFF` | Enable work-stealing scheduler |
| `THREAD_BUILD_MODULES` | `OFF` | Build experimental C++20 module target |
| `BUILD_BENCHMARKS` | `OFF` | Build benchmark targets |
| `BUILD_FUZZERS` | `OFF` | Build libFuzzer targets (requires Clang) |
| `ENABLE_ASAN` / `TSAN` / `UBSAN` | `OFF` | Enable sanitizer builds |

## Ecosystem Integration & Verification

`thread_system` sits at **Tier 1** of the 14-repository kcenon C++20 ecosystem, depending on `common_system` (Tier 0). Downstream consumers include `monitoring_system`, `network_system`, `messaging_system`, `file_trans_system`, `pacs_system`, `pacs_bridge` (integrated), `dicom_viewer` (transitive), and optionally `logger_system` and `database_system`.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/diagrams/ecosystem-self-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/assets/diagrams/ecosystem-self.svg">
  <img src="docs/assets/diagrams/ecosystem-self.svg" alt="kcenon 14-repository ecosystem topology highlighting thread_system">
</picture>

Builds and tests run in [ci.yml](.github/workflows/ci.yml) across Linux (GCC/Clang), macOS (Apple Clang), and Windows (MSVC), alongside [valgrind.yml](.github/workflows/valgrind.yml) and [coverage.yml](.github/workflows/coverage.yml). See [docs/contributing/VERIFICATION_GATES.md](docs/contributing/VERIFICATION_GATES.md) for current sanitizer exclusions and gate rules, [docs/ECOSYSTEM.md](docs/ECOSYSTEM.md) for dependency details, and [kcenon Ecosystem Overview](https://github.com/kcenon/common_system/blob/main/docs/ECOSYSTEM_OVERVIEW.md) for the full 14-repository catalog.

## Documentation

| Document | Description |
|----------|-------------|
| [Quick Start Guide](docs/guides/QUICK_START.md) | Setup, vcpkg, and first build |
| [Architecture](docs/ARCHITECTURE.md) | Core design, thread pools, and internals |
| [API Reference](docs/API_REFERENCE.md) | Public classes, queues, and error codes |
| [Features](docs/FEATURES.md) | Detailed feature overview |
| [Queue Selection Guide](docs/advanced/QUEUE_SELECTION_GUIDE.md) | Choosing between `job_queue` and `adaptive_job_queue` |
| [Benchmarks](docs/BENCHMARKS.md) | Reproducible benchmark suites and measurements |
| [Performance Baseline](docs/performance/BASELINE.md) | Interleaved A/B baselines and P0–P3 metrics |
| [Production Quality](docs/PRODUCTION_QUALITY.md) | CI, testing, coverage, and sanitizer status |
| [Release Metadata](docs/RELEASE_METADATA.md) | Tag conventions and source-local port notes |
| [SOUP Compliance](docs/SOUP.md) | IEC 62304 third-party software provenance |
| [Changelog](CHANGELOG.md) | Release history |
| [Documentation Index](docs/README.md) | Full documentation registry |

## Contributing & License

Contributions are welcome via Pull Request; see [docs/contributing/CONTRIBUTING.md](docs/contributing/CONTRIBUTING.md) and [GitHub Issues](https://github.com/kcenon/thread_system/issues).

Licensed under the Apache-2.0 WITH LLVM-exception license — see [LICENSE](LICENSE) for details.
