[![CI](https://github.com/kcenon/thread_system/actions/workflows/ci.yml/badge.svg)](https://github.com/kcenon/thread_system/actions/workflows/ci.yml)
[![Code Coverage](https://github.com/kcenon/thread_system/actions/workflows/coverage.yml/badge.svg)](https://github.com/kcenon/thread_system/actions/workflows/coverage.yml)
[![codecov](https://codecov.io/gh/kcenon/thread_system/branch/main/graph/badge.svg)](https://codecov.io/gh/kcenon/thread_system)
[![Coverage Status](https://img.shields.io/codecov/c/github/kcenon/thread_system/main?label=line%20coverage&logo=codecov)](https://codecov.io/gh/kcenon/thread_system)
[![Static Analysis](https://github.com/kcenon/thread_system/actions/workflows/static-analysis.yml/badge.svg)](https://github.com/kcenon/thread_system/actions/workflows/static-analysis.yml)
[![Documentation](https://github.com/kcenon/thread_system/actions/workflows/build-Doxygen.yaml/badge.svg)](https://github.com/kcenon/thread_system/actions/workflows/build-Doxygen.yaml)
[![License](https://img.shields.io/github/license/kcenon/thread_system)](https://github.com/kcenon/thread_system/blob/main/LICENSE)

# Thread System

**Status: active** | **최신 공개 릴리스:** [v1.0.0](https://github.com/kcenon/thread_system/releases/tag/v1.0.0)

> **Language:** [English](README.md) | **한국어**

동시성 프로그래밍의 민주화를 위해 설계된 현대적인 C++20 멀티스레딩 프레임워크입니다.

릴리스 태그는 `vMAJOR.MINOR.PATCH` 형식을 사용하며, v1.0.0의 루트 패키지 매니페스트와 CMake 프로젝트 버전은 모두 `1.0.0`입니다.
이전 릴리스의 버전 불일치와 소스 트리에 포함된 vcpkg 포트 버전은 [릴리스 메타데이터 참고 사항](docs/RELEASE_METADATA.md)에 정리되어 있습니다.

## 목차

- [Overview](#overview)
- [Quick Start](#quick-start)
- [Core Features](#core-features)
- [Performance Highlights](#performance-highlights)
- [Architecture Overview](#architecture-overview)
- [Documentation](#documentation)
- [Ecosystem Integration](#ecosystem-integration)
- [C++20 Module Support](#c20-module-support)
- [CMake Integration](#cmake-integration)
- [Examples](#examples)
- [Production Quality](#production-quality)
- [Platform Support](#platform-support)
- [Contributing](#contributing)
- [License](#license)

---

## Overview

Thread System은 고성능 thread-safe 애플리케이션 구축을 위한 직관적인 추상화와 견고한 구현을 제공하는 포괄적인 멀티스레딩 프레임워크입니다.

**핵심 가치(Key Value Propositions)**:
- **검증된 품질**: 최근 100회 ci.yml 실행 기준 CI 성공률 94% (2026-03-19~2026-04-15, 2026-09-13 측정), 49% 코드 커버리지
- **고성능**: 초당 1.16M 작업 처리(baseline), 비차단(non-blocking) lock-free MPMC 큐 옵션, 적응형 최적화
- **개발자 친화적**: 직관적 API, 포괄적 문서, 풍부한 예제
- **유연한 아키텍처**: 선택적 logger/monitoring 통합이 가능한 모듈식 설계
- **크로스 플랫폼**: 다중 컴파일러를 지원하는 Linux, macOS, Windows

**최신 업데이트(Latest Updates)**:
- ✅ Queue API 간소화: 8개 구현 → 2개 공개 타입 (adaptive_job_queue, job_queue)
- ✅ Hazard Pointer 구현 완료 - lock-free 큐가 프로덕션에 안전
- ✅ Lock-free 큐 핫 패스 최적화 (스레드별 hazard 회수 및 레코드 캐싱, `queue_contention_benchmark` 기준 4~15배 처리량 향상)
- ✅ 향상된 동기화 프리미티브 및 취소 토큰

---

## Quick Start

### Requirements

- **C++20 컴파일러**: GCC 13+ / Clang 17+ / MSVC 2022+ (`std::format`이 필수이며, 사용할 수 없으면 CMake 구성(configure)이 실패합니다)
- **CMake 3.20+**
- **[common_system](https://github.com/kcenon/common_system)**: 필수 의존성 (thread_system과 나란히 클론해야 함)

> **⚠️ 하위 영향(Downstream Impact)**: thread_system에 의존하는 시스템(필수: monitoring_system, network_system, messaging_system, file_trans_system, pacs_system, pacs_bridge [통합 모드], dicom_viewer [전이]; 선택: logger_system, database_system)은 이 컴파일러 요구사항을 상속합니다. 전체 생태계를 빌드할 때 컴파일러가 GCC 13+/Clang 17+를 충족하는지 확인하세요.

### Installation

```bash
# Clone repositories (common_system is required)
git clone https://github.com/kcenon/common_system.git
git clone https://github.com/kcenon/thread_system.git
cd thread_system

# Install dependencies
./scripts/dependency.sh  # Linux/macOS
./scripts/dependency.bat # Windows

# Build
./scripts/build.sh       # Linux/macOS
./scripts/build.bat      # Windows

# Run examples
./build/bin/minimal_thread_pool
```

### Installation via vcpkg

`kcenon-thread-system`은 공식 vcpkg 레지스트리가 아닌 [kcenon vcpkg 레지스트리](https://github.com/kcenon/vcpkg-registry)에 게시되어 있습니다. 매니페스트 모드(manifest mode)를 사용하고 `vcpkg-configuration.json`에 kcenon 레지스트리를 추가하세요:

```json
{
  "default-registry": {
    "kind": "builtin",
    "baseline": "d90a9b159c08169f39adcd1b0f1ac0ca12c4b96c"
  },
  "registries": [
    {
      "kind": "git",
      "repository": "https://github.com/kcenon/vcpkg-registry.git",
      "baseline": "40632164c62b2256579a27eda228c48b057cbee9",
      "packages": ["kcenon-*"]
    }
  ]
}
```

`vcpkg.json`에 의존성을 선언합니다:

```json
{
  "dependencies": [
    "kcenon-thread-system"
  ]
}
```

vcpkg 툴체인 파일로 구성(configure)합니다:

```bash
cmake -B build -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build build
```

`CMakeLists.txt`에서:
```cmake
find_package(thread_system CONFIG REQUIRED)
target_link_libraries(your_target PRIVATE thread_system::thread_system)
```

kcenon 레지스트리는 현재 0.3.2를 제공하며, v1.0.0은 아직 게시되지 않았습니다. v1.0.0으로 빌드하려면 [FetchContent](#with-fetchcontent)를 사용하세요.

### Basic Usage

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
    // Create thread pool
    auto pool = std::make_shared<thread_pool>("MyPool");

    // Add workers
    std::vector<std::unique_ptr<thread_worker>> workers;
    const unsigned worker_count = std::max(1u, std::thread::hardware_concurrency());
    for (unsigned i = 0; i < worker_count; ++i) {
        workers.push_back(std::make_unique<thread_worker>());
    }
    if (auto r = pool->enqueue_batch(std::move(workers)); r.is_err()) {
        std::cerr << "enqueue_batch failed: " << r.error().message << "\n";
        return 1;
    }

    // Start processing
    if (auto r = pool->start(); r.is_err()) {
        std::cerr << "start failed: " << r.error().message << "\n";
        return 1;
    }

    // Submit tasks; submit() returns a future for each result
    std::vector<std::future<int>> results;
    for (int i = 0; i < 1000; ++i) {
        results.push_back(pool->submit([i] { return i * 2; }));
    }

    long long total = 0;
    for (auto& f : results) {
        total += f.get();
    }
    std::cout << "Sum of results: " << total << "\n";  // 999000

    // Clean shutdown: stop(false) lets running jobs finish but does not run
    // jobs that are still queued, so the results are collected first (above).
    if (auto r = pool->stop(); r.is_err()) {
        std::cerr << "stop failed: " << r.error().message << "\n";
        return 1;
    }
    return 0;
}
```

**📖 [전체 시작 가이드 →](docs/guides/QUICK_START.md)**

---

## Core Features

### Thread Pool System
- **표준 스레드 풀(Standard Thread Pool)**: mutex 기반 `job_queue` 위에서 동작하는 다중 워커 풀
- **타입드 스레드 풀(Typed Thread Pool)**: 타입 인식 라우팅을 갖춘 우선순위 기반 스케줄링
- **동적 워커 관리(Dynamic Worker Management)**: 런타임에 워커 추가/제거
- **이중 API(Dual API)**: Result 기반(상세 오류)과 편의 API(간단)

### Queue Implementations (Simplified to 2 Public Types)
Kent Beck의 Simple Design 원칙에 따라 이제 2개의 공개 큐 타입만 제공합니다:
- **Adaptive Queue** (권장): mutex와 lock-free 모드 사이를 자동 전환하는 자동 최적화 큐
- **Standard Queue**: 블로킹 대기와 정확한 크기 추적을 갖춘 Mutex 기반 FIFO(선택적 크기 제한 지원)
- **Queue Factory**: 컴파일 타임 선택을 통한 요구사항 기반 큐 생성
- **Capability Introspection**: 큐 특성(exact_size, lock_free 등)에 대한 런타임 조회

> **참고**: `bounded_job_queue`는 이제 선택적 `max_size` 파라미터를 갖춘 `job_queue`로 통합되었습니다.
> 내부 구현(`lockfree_job_queue`, `concurrent_queue`)은 `detail::` 네임스페이스에 있습니다.

> **`thread_pool`이 사용하는 큐**: `thread_pool`은 워커를 mutex 기반 `job_queue`(기본 큐 또는 생성자에 전달한 큐)
> 위에서 실행합니다. `adaptive_job_queue`는 독립적으로 쓰는 큐이며 `thread_pool`은 이를 사용하지 않습니다.
> `policy_queue` 어댑터(`make_standard_queue_adapter()`, `make_lockfree_queue_adapter()`)로 만든 풀은 아직
> 워커를 받지 못하므로, 풀 워커를 lock-free 큐 위에서 실행할 수는 없습니다. lock-free 큐를 직접 쓰려면
> `policy::performance_first`로 `adaptive_job_queue`를 생성하십시오.

### Advanced Features
- **Hazard Pointers**: Lock-free 구조를 위한 안전한 메모리 회수
- **Cancellation Tokens**: 계층적 지원을 갖춘 협력적 취소
- **Service Registry**: 경량 의존성 주입 컨테이너
- **Synchronization Primitives**: 타임아웃과 술어(predicate)를 갖춘 향상된 래퍼
- **Worker Policies**: 세밀한 제어(스케줄링, 유휴 동작, CPU 친화성)

### Error Handling
- 공개 API는 `kcenon::common::Result<T>` 또는 `kcenon::common::VoidResult`를 반환합니다. Quick Start와 같이 `is_err()`로 확인하고 `error().message`를 읽습니다.
- `get_error_code(...)` 같은 thread 전용 오류 코드와 헬퍼는 `include/kcenon/thread/core/error_handling.h`에 있습니다.
- 이전의 `thread::result<T>`, `thread::result_void`, `thread::error` 타입은 제거되었습니다.

**📚 [상세 기능 →](docs/FEATURES.md)**

---

## Performance Highlights

**플랫폼**: Apple M1 @ 3.2GHz, 16GB RAM, macOS Sonoma

| 메트릭 | 값 | 구성 |
|--------|-------|---------------|
| **프로덕션 처리량** | 1.16M jobs/s | 10 워커, 실제 워크로드 |
| **타입드 풀** | 1.24M jobs/s | 6 워커, 6.9% 향상 |
| **Lock-free 큐** | 2.4–16.2M pairs/s | 비차단 MPMC (`queue_contention_benchmark`, 1–16 스레드) |
| **작업 지연 (P50)** | 77 ns | 마이크로초 이하 |
| **메모리 기준선** | <1 MB | 8 워커 |
| **스케일링 효율** | 96% | 8 워커까지 |

### Queue Performance Comparison

| 큐 타입 | 특성 | 적합 대상 |
|-----------|------|----------|
| Mutex Queue (`job_queue`) | 블로킹 대기, 정확한 `size()`, `queue_contention_benchmark` 최고 처리량 (9.1–41.0M pairs/s, 1–16 스레드) | `thread_pool` 기본값 및 일반 워크로드 |
| Adaptive (`adaptive_job_queue`) | 런타임 모드 전환 (`mutex` / `lock_free`) | 정확한 크기 보장과 비차단 모드 간 전환이 필요한 워크로드 |
| Lock-free (`detail::lockfree_job_queue`) | 비차단 진행 보장 (`lock_free = true`, 스레드별 hazard 회수; 2.4–16.2M pairs/s, 1–16 스레드) | 뮤텍스 블로킹 없이 lock-free 진행 보장이 필요한 워크로드 |

### Worker Scaling

| 워커 수 | 속도 향상 | 효율 | 등급 |
|---------|---------|------------|--------|
| 2 | 2.0x | 99% | 🥇 Excellent |
| 4 | 3.9x | 97.5% | 🥇 Excellent |
| 8 | 7.7x | 96% | 🥈 Very Good |
| 16 | 15.0x | 94% | 🥈 Very Good |

**⚡ [전체 벤치마크 →](docs/BENCHMARKS.md)**

---

## Architecture Overview

### Modular Design

```
┌─────────────────────────────────────────┐
│         Thread System Core              │
│  ┌───────────────────────────────────┐  │
│  │  Thread Pool & Workers            │  │
│  │  - Standard Pool                  │  │
│  │  - Typed Pool (Priority)          │  │
│  │  - Dynamic Worker Management      │  │
│  └───────────────────────────────────┘  │
│  ┌───────────────────────────────────┐  │
│  │  Queue Implementations            │  │
│  │  - Adaptive Queue (recommended)   │  │
│  │  - Standard Queue (blocking wait) │  │
│  │  - Internal: lock-free MPMC       │  │
│  └───────────────────────────────────┘  │
│  ┌───────────────────────────────────┐  │
│  │  Advanced Features                │  │
│  │  - Hazard Pointers                │  │
│  │  - Cancellation Tokens            │  │
│  │  - Service Registry               │  │
│  │  - Worker Policies                │  │
│  └───────────────────────────────────┘  │
└─────────────────────────────────────────┘

Optional Integration Projects (Separate Repos):
┌──────────────────┐  ┌──────────────────┐
│  Logger System   │  │ Monitoring System│
│  - Async logging │  │ - Real-time      │
│  - Multi-target  │  │   metrics        │
│  - High-perf     │  │ - Observability  │
└──────────────────┘  └──────────────────┘
```

### Key Components

- **thread_base**: 라이프사이클 관리를 갖춘 추상 스레드 클래스
- **thread_pool**: mutex 기반 `job_queue` 위에서 동작하는 다중 워커 풀
- **typed_thread_pool**: 타입 인식 라우팅을 갖춘 우선순위 스케줄링
- **adaptive_job_queue**: 자동 최적화 큐 (권장 기본값)
- **job_queue**: 블로킹 대기 지원을 갖춘 Mutex 기반 큐
- **hazard_pointer**: Lock-free 구조를 위한 안전한 메모리 회수
- **cancellation_token**: 협력적 취소 메커니즘

**🏗️ [아키텍처 가이드 →](docs/advanced/ARCHITECTURE.md)**

---

## Documentation

### Getting Started
- 📖 [Quick Start Guide](docs/guides/QUICK_START.md) - 5분 만에 시작하기
- 🔧 [Build Guide](docs/guides/BUILD_GUIDE.md) - 상세 빌드 지침
- 🚀 [User Guide](docs/advanced/USER_GUIDE.md) - 포괄적인 사용 가이드

### Core Documentation
- 📚 [Features](docs/FEATURES.md) - 상세 기능 설명
- ⚡ [Benchmarks](docs/BENCHMARKS.md) - 포괄적인 성능 데이터
- 📋 [API Reference](docs/advanced/API_REFERENCE.md) - 완전한 API 문서
- 🏛️ [Architecture](docs/advanced/ARCHITECTURE.md) - 시스템 설계 및 내부 구조

### Advanced Topics
- 🔬 [Performance Baseline](docs/performance/BASELINE.md) - 기준선 메트릭 및 회귀 감지
- 🛡️ [Production Quality](docs/PRODUCTION_QUALITY.md) - CI/CD, 테스트, 품질 메트릭
- 🧩 [C++20 Concepts](docs/advanced/CPP20_CONCEPTS.md) - 스레드 연산을 위한 타입 안전 제약
- 📁 [Project Structure](docs/PROJECT_STRUCTURE.md) - 상세 코드베이스 구성
- ⚠️ [Known Issues](docs/advanced/KNOWN_ISSUES.md) - 현재 제약 및 우회 방법
- 📗 [Queue Selection Guide](docs/advanced/QUEUE_SELECTION_GUIDE.md) - 올바른 큐 선택
- 🔄 [Queue Backward Compatibility](docs/QUEUE_BACKWARD_COMPATIBILITY.md) - 마이그레이션 및 호환성

### Development
- 🤝 [Contributing](docs/contributing/CONTRIBUTING.md) - 기여 방법
- 🔍 [Troubleshooting](docs/guides/TROUBLESHOOTING.md) - 일반적인 문제 및 해결
- ❓ [FAQ](docs/guides/FAQ.md) - 자주 묻는 질문
- 🔄 [Migration Guide](docs/advanced/MIGRATION.md) - 이전 버전에서 업그레이드

### API Documentation (Doxygen)

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target docs
# Open documents/html/index.html
```

---

## Ecosystem Integration

### Ecosystem Dependency Map

실선 화살표 = 필수 생태계 의존성; 점선 화살표 = 선택적 또는 통합 모드 의존성.

```mermaid
graph TD
    common["Tier 0: common_system"]
    thread["Tier 1: thread_system"]
    container["Tier 1: container_system"]
    logger["Tier 2: logger_system"]
    monitoring["Tier 3: monitoring_system"]
    database["Tier 3: database_system"]
    network["Tier 4: network_system (Zero-Asio)"]
    messaging["Tier 5: messaging_system (experimental)"]
    file_trans["Tier 5: file_trans_system"]
    pacs["Tier 5: pacs_system"]
    bridge["Tier 6: pacs_bridge"]
    viewer["Tier 6: dicom_viewer"]

    thread --> common
    container --> common
    logger --> common
    logger -.-> thread
    monitoring --> common
    monitoring --> thread
    monitoring -.-> logger
    monitoring -.-> network
    database --> common
    database -.-> thread
    database -.-> container
    database -.-> logger
    database -.-> monitoring
    network --> common
    network --> thread
    messaging --> common
    messaging --> thread
    messaging --> container
    messaging -.-> network
    messaging -.-> logger
    messaging -.-> monitoring
    messaging -.-> database
    file_trans --> common
    file_trans --> thread
    file_trans --> container
    file_trans --> network
    file_trans -.-> logger
    pacs --> common
    pacs --> thread
    pacs --> container
    pacs --> logger
    pacs --> network
    pacs -.-> database
    pacs -.-> monitoring
    bridge -.-> pacs
    bridge -.-> messaging
    bridge -.-> network
    viewer --> pacs
```

> **생태계 참조(Ecosystem reference)**:
> - [common_system](https://github.com/kcenon/common_system) — Tier 0: `IExecutor` 인터페이스 및 `Result<T>` 패턴 (필수 의존성)
> - 필수 소비자: [monitoring_system](https://github.com/kcenon/monitoring_system), [network_system](https://github.com/kcenon/network_system), [messaging_system](https://github.com/kcenon/messaging_system), [file_trans_system](https://github.com/kcenon/file_trans_system), [pacs_system](https://github.com/kcenon/pacs_system), [pacs_bridge](https://github.com/kcenon/pacs_bridge) (통합 모드), [dicom_viewer](https://github.com/kcenon/dicom_viewer) (전이)
> - 선택적 소비자: [logger_system](https://github.com/kcenon/logger_system), [database_system](https://github.com/kcenon/database_system)
> - 생태계 전체 문서: [docs/ECOSYSTEM.md](docs/ECOSYSTEM.md) | [kcenon 생태계 개요](https://github.com/kcenon/common_system/blob/main/docs/ECOSYSTEM_OVERVIEW.md)

### Project Ecosystem

이 프로젝트는 모듈식 생태계의 일부입니다:

```
thread_system (core interfaces)
    ↑                    ↑
logger_system    monitoring_system
```

### Optional Components

- **[logger_system](https://github.com/kcenon/logger_system)**: 고성능 비동기 로깅
- **[monitoring_system](https://github.com/kcenon/monitoring_system)**: 실시간 메트릭 및 모니터링
- **[integration_example](examples/integration_example)**: mock ILogger/IMonitor 서비스를 사용하는 스레드 풀 통합 예제 (기본 빌드에 포함)

### Integration Benefits

- **플러그 앤 플레이(Plug-and-play)**: 필요한 컴포넌트만 사용
- **인터페이스 기반(Interface-driven)**: 깔끔한 추상화로 쉬운 교체 가능
- **성능 최적화(Performance-optimized)**: 각 시스템이 고유 도메인에 최적화
- **통합 생태계(Unified ecosystem)**: 일관된 API 설계

**🌐 [생태계 통합 가이드 →](docs/ECOSYSTEM.md)** | **[kcenon 생태계 개요 →](https://github.com/kcenon/common_system/blob/main/docs/ECOSYSTEM_OVERVIEW.md)**

---

## C++20 Module Support

Thread System은 헤더 기반 인터페이스의 대안으로 C++20 모듈 지원을 제공합니다.

### Requirements for Modules
- **CMake 3.28+**
- **Clang 16+, GCC 14+, 또는 MSVC 2022 17.4+**
- 모듈을 지원하는 **common_system**

### Building with Modules

```bash
cmake -B build -DTHREAD_BUILD_MODULES=ON
cmake --build build
```

### Using Modules

```cpp
// Instead of includes:
// #include <kcenon/thread/core/thread_pool.h>

// Use module import:
import kcenon.thread;

int main() {
    using namespace kcenon::thread;

    auto pool = std::make_shared<thread_pool>("MyPool");
    pool->start();
    // ...
}
```

### Module Structure

| 모듈 | 내용 |
|--------|----------|
| `kcenon.thread` | 기본 모듈 (모든 파티션 임포트) |
| `kcenon.thread:core` | 스레드 풀, 워커, 작업, 취소 |
| `kcenon.thread:queue` | 큐 구현 (job_queue, adaptive_job_queue) |

> **참고**: C++20 모듈은 실험적입니다. 헤더 기반 인터페이스가 기본 API로 유지됩니다.

---

## CMake Integration

### Basic Integration

```cmake
# Using as subdirectory. Add common_system first: thread_system links
# kcenon::common_system when that target exists.
add_subdirectory(common_system)
add_subdirectory(thread_system)

target_link_libraries(your_target PRIVATE thread_system)
```

thread_system은 `kcenon::common_system` 타깃이 있으면 이를 링크하고(common_system `main`이 이 타깃을 정의합니다), 없으면 찾은 common_system 헤더의 include 디렉터리(예: 형제 체크아웃)를 소비자에게 내보냅니다.

### With FetchContent

thread_system은 common_system을 직접 가져오지 않습니다. common_system을 먼저 가져온 뒤 `COMMON_SYSTEM_INCLUDE_DIR`이 그 헤더를 가리키도록 설정하세요. 아래 예시는 thread_system v1.0.0과 common_system v0.2.0을 고정(pin)합니다:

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
    GIT_TAG v1.0.0  # Pin to a specific release tag; do NOT use main
)
FetchContent_MakeAvailable(thread_system)

target_link_libraries(your_target PRIVATE thread_system)
```

### With vcpkg

레지스트리 구성, 매니페스트, CMake 타깃은 [Installation via vcpkg](#installation-via-vcpkg)를 참조하세요.

> **참고**: `kcenon-thread-system`은 `kcenon-common-system`에 의존하며, vcpkg가 kcenon 레지스트리에서 자동으로 설치합니다(이 포트는 공식 vcpkg 레지스트리에도 있습니다). vcpkg로 설치할 때는 common_system을 별도로 체크아웃할 필요가 없습니다.

이 저장소의 `vcpkg.json`에 있는 `testing`, `logging`, `development` 기능(feature)은 thread_system 자체를 매니페스트 모드로 빌드할 때만 적용되며, 게시된 포트는 기능을 선언하지 않습니다.

---

## Examples

### Sample Applications

- **[minimal_thread_pool](examples/minimal_thread_pool)**: logger 의존성 없는 기본 스레드 풀 사용법
- **[typed_thread_pool_sample](examples/typed_thread_pool_sample)**: 우선순위 기반 작업 스케줄링 (소스만 제공, 기본 빌드에서 제외)
- **[adaptive_queue_sample](examples/adaptive_queue_sample)**: 큐 성능 비교
- **[queue_factory_sample](examples/queue_factory_sample)**: 요구사항 기반 큐 생성
- **[queue_capabilities_sample](examples/queue_capabilities_sample)**: 런타임 기능 인트로스펙션
- **[hazard_pointer_sample](examples/hazard_pointer_sample)**: Lock-free 메모리 회수 (소스만 제공, 기본 빌드에서 제외)
- **[integration_example](examples/integration_example)**: mock ILogger/IMonitor 서비스를 사용한 스레드 풀 통합

### Running Examples

```bash
# Build all examples
cmake -B build
cmake --build build

# Run specific example
./build/bin/minimal_thread_pool
./build/bin/adaptive_queue_sample
```

---

## Production Quality

### Quality Metrics

- ✅ **CI 성공률 94%** (최근 100회 ci.yml 실행, 2026-03-19~2026-04-15, 2026-09-13 측정)
- ✅ **49% 코드 커버리지** (포괄적인 테스트 스위트)
- ✅ **ThreadSanitizer 경고 제로** (프로덕션 코드)
- ✅ **AddressSanitizer 누수 제로** - 100% RAII 준수
- ✅ **다중 플랫폼 지원**: Linux, macOS, Windows
- ✅ **다중 컴파일러**: GCC 13+, Clang 17+, MSVC 2022+

### Thread Safety

다음을 다루는 **70+ 스레드 안전성 테스트**:
- 단일 생산자/소비자
- 다중 생산자/다중 소비자 (MPMC)
- 적응형 큐 모드 전환
- 엣지 케이스 (shutdown, overflow, underflow)

**ThreadSanitizer**: [`.github/workflows/ci.yml`](.github/workflows/ci.yml)의 `Sanitizer / thread` 잡은 단위 테스트 실행 파일(`*_unit`)을 ThreadSanitizer로 실행하며, 워크플로에 나열된 알려진 문제 9건을 제외합니다. 자세한 내용은 [CI Verification Gates](docs/contributing/VERIFICATION_GATES.md)를 참조하세요.

### Resource Management

**RAII 준수: Grade A**
- 100% 스마트 포인터 사용
- 수동 메모리 관리 없음
- 예외 안전 정리(cleanup)
- 메모리 누수 제로 (AddressSanitizer 검증)

**🛡️ [프로덕션 품질 상세 →](docs/PRODUCTION_QUALITY.md)**

---

## Platform Support

### Supported Platforms

| 플랫폼 | 컴파일러 | 상태 |
|----------|-----------|--------|
| **Linux** | GCC 13+, Clang 17+ | ✅ 완전 지원 |
| **macOS** | Apple Clang (`std::format`을 지원하는 Xcode; CI: `macos-latest`) | ✅ 완전 지원 |
| **Windows** | MSVC 2022+ | ✅ 완전 지원 |

### Architecture Support

| 아키텍처 | 상태 |
|--------------|--------|
| x86-64 | ✅ 완전 지원 |
| ARM64 (Apple Silicon, Graviton) | ✅ 완전 지원 |
| ARMv7 | ⚠️ 미검증 |
| RISC-V | ⚠️ 미검증 |

---

## Contributing

기여를 환영합니다! 자세한 내용은 [기여 가이드](docs/contributing/CONTRIBUTING.md)를 참조하세요.

### Development Workflow

1. 리포지토리 포크
2. 기능 브랜치 생성 (`git checkout -b feature/amazing-feature`)
3. 테스트와 함께 변경 사항 작성
4. 로컬에서 테스트 실행 (`ctest --verbose`)
5. 변경 사항 커밋 (`git commit -m 'Add amazing feature'`)
6. 브랜치 푸시 (`git push origin feature/amazing-feature`)
7. Pull Request 열기

### Code Standards

- 현대 C++ 모범 사례 준수
- RAII 및 스마트 포인터 사용
- 포괄적인 단위 테스트 작성
- 일관된 포맷팅 유지 (clang-format)
- 문서 업데이트

---

## Support

- **Issues**: [GitHub Issues](https://github.com/kcenon/thread_system/issues)
- **Email**: kcenon@naver.com

---

## License

이 프로젝트는 Apache-2.0 WITH LLVM-exception 라이선스에 따라 배포됩니다 - 자세한 내용은 [LICENSE](LICENSE) 파일을 참조하세요.

---

## Acknowledgments

- 현대 동시성 프로그래밍 패턴과 모범 사례에서 영감을 받았습니다
- 최대 성능과 안전성을 위해 C++20 기능(GCC 13+, Clang 17+, MSVC 2022+)으로 구축되었습니다
- 관리자: kcenon@naver.com

---

<p align="center">
  Made with ❤️ by 🍀☀🌕🌥 🌊
</p>
