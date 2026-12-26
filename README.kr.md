[![CI](https://github.com/kcenon/thread_system/actions/workflows/ci.yml/badge.svg)](https://github.com/kcenon/thread_system/actions/workflows/ci.yml)
[![Code Coverage](https://github.com/kcenon/thread_system/actions/workflows/coverage.yml/badge.svg)](https://github.com/kcenon/thread_system/actions/workflows/coverage.yml)
[![Static Analysis](https://github.com/kcenon/thread_system/actions/workflows/static-analysis.yml/badge.svg)](https://github.com/kcenon/thread_system/actions/workflows/static-analysis.yml)
[![Documentation](https://github.com/kcenon/thread_system/actions/workflows/build-Doxygen.yaml/badge.svg)](https://github.com/kcenon/thread_system/actions/workflows/build-Doxygen.yaml)

# Thread System

**Status: active** | **최신 공개 릴리스:** [v1.0.0](https://github.com/kcenon/thread_system/releases/tag/v1.0.0)

> **Language:** [English](README.md) | **한국어**

## 개요

`thread_system`은 [kcenon](https://github.com/kcenon) 에코시스템의 C++20 멀티스레딩 프레임워크로, 스레드 풀, 작업 큐, 해저드 포인터(hazard pointer), 협력적 취소(cooperative cancellation) 기능을 제공합니다. 릴리스 태그는 `vMAJOR.MINOR.PATCH` 형식을 사용하며 [VERSION](VERSION)에 `2.0.0`이 준비 중입니다(최신 공개 릴리스는 `v1.0.0`, [docs/RELEASE_METADATA.md](docs/RELEASE_METADATA.md) 참조).

벤치마크 스위트와 측정 방법론 및 수치는 [docs/BENCHMARKS.kr.md](docs/BENCHMARKS.kr.md) 및 [docs/performance/BASELINE.kr.md](docs/performance/BASELINE.kr.md)에서, CI 검증 및 테스트 지표는 [docs/PRODUCTION_QUALITY.kr.md](docs/PRODUCTION_QUALITY.kr.md)에서 별도로 관리합니다.

## 주요 기능

- **스레드 풀**: `thread_pool`과 우선순위 기반 작업 라우팅을 지원하는 `typed_thread_pool`, 동적 워커 관리 및 `common_system` 기반 `kcenon::common::Result<T>` / `VoidResult` 오류 처리.
- **큐 구현**: 두 가지 공개 큐 타입 — `job_queue`(뮤텍스 기반 FIFO, 블로킹 대기, 정확한 `size()`, 선택적 `max_size`)와 `adaptive_job_queue`(뮤텍스 및 내부 256슬롯 세그먼트 FAAArrayQueue `detail::lockfree_job_queue` 모드 전환). `thread_pool`은 워커를 `job_queue`에서 실행하며 `adaptive_job_queue`는 독립 실행 큐로 사용합니다([큐 선택 가이드](docs/advanced/QUEUE_SELECTION_GUIDE.md) 참조).
- **동시성 프리미티브**: `safe_hazard_pointer` 메모리 회수, 계층형 `cancellation_token`, `service_registry` 및 워커 정책(스케줄링, 유휴 동작, CPU 친화도).
- **C++20 모듈 (실험적)**: 선택적 `kcenon.thread` 모듈 타깃 (`THREAD_BUILD_MODULES=ON`, CMake 3.28+, Clang 16+ / GCC 14+ / MSVC 2022 17.4+).

## 시작하기

### 요구사항

| 의존성 | 버전 | 필수 | 비고 |
|--------|------|------|------|
| C++20 컴파일러 | GCC 13+ / Clang 17+ / Apple Clang 12+ / MSVC 19.30+ (2022+) | 예 | `std::format` 필수; 하위 의존 라이브러리도 GCC 13+ / Clang 17+ 요구 |
| CMake | 3.20+ | 예 | C++20 모듈은 3.28+ 필요 |
| [common_system](https://github.com/kcenon/common_system) | latest | 예 | 필수 Tier 0 의존성 (`Result<T>`, `IExecutor`, Concepts) |

### vcpkg를 통한 설치

`vcpkg-configuration.json`에 [kcenon vcpkg 레지스트리](https://github.com/kcenon/vcpkg-registry)를 설정한 뒤 설치합니다:

```bash
vcpkg install kcenon-thread-system
```

`CMakeLists.txt`:

```cmake
find_package(thread_system CONFIG REQUIRED)
target_link_libraries(your_target PRIVATE thread_system::thread_system)
```

HEAD 기준 소스 내 오버레이 [`vcpkg-ports/kcenon-thread-system/vcpkg.json`](vcpkg-ports/kcenon-thread-system/vcpkg.json)는 `1.0.0`을 선언하며, 공개된 [kcenon vcpkg 레지스트리](https://github.com/kcenon/vcpkg-registry)는 현재 `0.3.2#3`을 제공합니다. `v1.0.0` 빌드는 아래 `FetchContent` 방식이나 오버레이 포트를 사용하세요.

### 소스 빌드 및 FetchContent

```bash
git clone https://github.com/kcenon/common_system.git
git clone https://github.com/kcenon/thread_system.git
cd thread_system
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

`FetchContent` 사용 시(`common_system`을 먼저 가져오고 `COMMON_SYSTEM_INCLUDE_DIR` 지정):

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

### 기본 사용 예제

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

## 빌드 옵션

| 옵션 | 기본값 | 설명 |
|------|--------|------|
| `KCENON_WITH_COMMON_SYSTEM` | `ON` | 필수 `common_system` 통합 |
| `KCENON_WITH_LOGGER_SYSTEM` | `OFF` | 선택적 폐기 예정 `logger_system` 통합 |
| `THREAD_BUILD_INTEGRATION_TESTS` | `ON` | 통합 테스트 빌드 |
| `THREAD_ENABLE_WORK_STEALING` | `OFF` | Work-stealing 스케줄러 활성화 |
| `THREAD_BUILD_MODULES` | `OFF` | 실험적 C++20 모듈 타깃 빌드 |
| `BUILD_BENCHMARKS` | `OFF` | 벤치마크 타깃 빌드 |
| `BUILD_FUZZERS` | `OFF` | libFuzzer 타깃 빌드 (Clang 필요) |
| `ENABLE_ASAN` / `TSAN` / `UBSAN` | `OFF` | 새니타이저 빌드 활성화 |

## 에코시스템 통합 및 검증

`thread_system`은 14개 저장소 kcenon C++20 에코시스템의 **Tier 1**에 위치하며 `common_system`(Tier 0)에 의존합니다. 하위 소비자로 `monitoring_system`, `network_system`, `messaging_system`, `file_trans_system`, `pacs_system`, `pacs_bridge`(통합 모드), `dicom_viewer`(전이 의존) 및 선택적 소비자 `logger_system`, `database_system`이 있습니다.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/diagrams/ecosystem-self-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/assets/diagrams/ecosystem-self.svg">
  <img src="docs/assets/diagrams/ecosystem-self.svg" alt="thread_system이 강조된 kcenon 14개 저장소 에코시스템 토폴로지">
</picture>

Linux(GCC/Clang), macOS(Apple Clang), Windows(MSVC) 환경에서 [ci.yml](.github/workflows/ci.yml)을 통해 빌드와 테스트가 실행되며, [valgrind.yml](.github/workflows/valgrind.yml)과 [coverage.yml](.github/workflows/coverage.yml)도 함께 운영됩니다. 새니타이저 제외 항목 및 게이트 규칙은 [docs/contributing/VERIFICATION_GATES.md](docs/contributing/VERIFICATION_GATES.md), 의존성 상세는 [docs/ECOSYSTEM.md](docs/ECOSYSTEM.md), 전체 14개 저장소 카탈로그는 [kcenon Ecosystem Overview](https://github.com/kcenon/common_system/blob/main/docs/ECOSYSTEM_OVERVIEW.md)를 참조하세요.

## 문서

| 문서 | 설명 |
|------|------|
| [빠른 시작 가이드](docs/guides/QUICK_START.kr.md) | 환경 설정, vcpkg 및 첫 빌드 |
| [아키텍처](docs/ARCHITECTURE.kr.md) | 핵심 설계, 스레드 풀 및 내부 구조 |
| [API 레퍼런스](docs/API_REFERENCE.kr.md) | 공개 클래스, 큐 및 오류 코드 |
| [주요 기능](docs/FEATURES.kr.md) | 상세 기능 개요 |
| [큐 선택 가이드](docs/advanced/QUEUE_SELECTION_GUIDE.md) | `job_queue`와 `adaptive_job_queue` 선택 기준 |
| [벤치마크](docs/BENCHMARKS.kr.md) | 재현 가능한 벤치마크 스위트 및 측정 결과 |
| [성능 기준선](docs/performance/BASELINE.kr.md) | 인터리브 A/B 기준선 및 P0–P3 지표 |
| [프로덕션 품질](docs/PRODUCTION_QUALITY.kr.md) | CI, 테스트, 커버리지 및 새니타이저 현황 |
| [릴리스 메타데이터](docs/RELEASE_METADATA.md) | 태그 규칙 및 소스 내 포트 메타데이터 안내 |
| [SOUP 준수](docs/SOUP.md) | IEC 62304 서드파티 소프트웨어 출처 |
| [변경 이력](CHANGELOG.md) | 릴리스 이력 |
| [문서 색인](docs/README.md) | 전체 문서 레지스트리 |

## 기여 및 라이선스

기여는 Pull Request로 환영하며, 가이드라인은 [docs/contributing/CONTRIBUTING.kr.md](docs/contributing/CONTRIBUTING.kr.md) 및 [GitHub Issues](https://github.com/kcenon/thread_system/issues)를 참조하세요.

Apache-2.0 WITH LLVM-exception — 자세한 내용은 [LICENSE](LICENSE) 파일을 참조하세요.
