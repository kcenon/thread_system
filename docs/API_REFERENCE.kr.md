---
doc_id: "THR-API-001"
doc_title: "thread_system API 레퍼런스"
doc_version: "2.0.0"
doc_date: "2026-12-20"
doc_status: "Released"
project: "thread_system"
category: "API"
---

# thread_system API 레퍼런스

> **SSOT**: This document is the single source of truth for **thread_system API 레퍼런스**.

> **버전**: 2.0.0
> **최종 업데이트**: 2026-12-20
> **언어**: [English](API_REFERENCE.md) | **한국어**

## 목차

1. [네임스페이스](#네임스페이스)
2. [thread_pool (권장)](#thread_pool-권장)
3. [typed_thread_pool](#typed_thread_pool)
4. [Queue Factory](#queue-factory)
5. [Concurrent 큐](#concurrent-큐)
6. [동기화 프리미티브](#동기화-프리미티브)
7. [성능 비교](#성능-비교)
8. [사용 예시](#사용-예시)
9. [Diagnostics API](#diagnostics-api)
10. [마이그레이션 가이드](#마이그레이션-가이드)
11. [DAG Scheduler](#dag-scheduler)
12. [작업 훔치기 덱 (Work-Stealing Deque)](#작업-훔치기-덱-work-stealing-deque)
13. [NUMA 토폴로지](#numa-토폴로지)
14. [작업 훔치기 유틸리티](#작업-훔치기-유틸리티)

---

## 네임스페이스

### `kcenon::thread`

thread_system의 모든 공개 API는 이 네임스페이스에 포함됩니다.

**포함 항목**:
- `thread_pool` - 태스크 기반 스레드 풀
- `typed_thread_pool_t` - 타입 안전 우선순위 스레드 풀
- `job_queue` - 정확한 `size()` 및 선택적 `max_size`를 지원하는 뮤텍스 FIFO 작업 큐
- `adaptive_job_queue` - 정책 기반 적응형 큐 (뮤텍스 / 락프리 모드 전환)
- `queue_factory` - 표준/적응형/요구사항 기반 큐 팩토리
- `detail::lockfree_job_queue` - 내부 256슬롯 캐시라인 치환 세그먼트 FAAArrayQueue MPMC (`#822`)
- `detail::concurrent_queue<T>` - 내부 세밀한 잠금 기반 범용 MPMC 큐
- `dag_scheduler` - 의존성 인식 DAG 태스크 스케줄러
- 동기화 및 회수 프리미티브 (`safe_hazard_pointer`, `cancellation_token`, `sync_primitives`)

---

## thread_pool (권장)

### 개요

**헤더**: `#include <kcenon/thread/thread_pool.h>`

**설명**: 고성능 태스크 기반 스레드 풀

**주요 기능**:
- Future/Promise 패턴
- 우선순위 기반 태스크 실행 (선택사항)
- 동적 워커 설정
- Common system IExecutor 통합 (사용 가능 시)

> **참고**: Work-stealing은 계획 중이지만 아직 구현되지 않았습니다. 설정 옵션은 `config.h`를 참조하세요.

### 생성 및 사용

```cpp
#include <kcenon/thread/thread_pool.h>

using namespace kcenon::thread;

// 4개의 워커 스레드로 생성
thread_pool pool(4);

// 태스크 추가 (결과 있음)
auto future = pool.enqueue([]() {
    return 42;
});

// 결과 대기
int result = future.get();  // 42

// Fire-and-forget 태스크
pool.enqueue([]() {
    std::cout << "백그라운드 태스크" << std::endl;
});
```

### 핵심 메서드

#### `enqueue()`

```cpp
template<typename F, typename... Args>
auto enqueue(F&& func, Args&&... args)
    -> std::future<std::invoke_result_t<F, Args...>>;
```

**설명**: 태스크를 큐에 추가하고 Future 반환

**매개변수**:
- `func`: 실행할 함수 또는 람다
- `args...`: 함수 인수

**반환값**: `std::future<Result>` - 태스크 결과

**예시**:
```cpp
// 매개변수 없는 함수
auto future1 = pool.enqueue([]() { return 42; });

// 매개변수 있는 함수
auto future2 = pool.enqueue([](int x, int y) { return x + y; }, 10, 20);

// 멤버 함수
struct Calculator {
    int add(int x, int y) { return x + y; }
};
Calculator calc;
auto future3 = pool.enqueue(&Calculator::add, &calc, 10, 20);
```

#### `thread_count()`

```cpp
size_t thread_count() const noexcept;
```

**설명**: 워커 스레드 수 반환

### 성능 특성

| 메트릭 | 값 | 비고 |
|--------|-------|-------|
| 처리량 | ~1M ops/sec | 워크로드에 따라 다름 |
| 지연시간 (p50) | ~1 μs | 태스크 스케줄링 |
| 확장성 | 16코어까지 선형에 가까움 | 태스크 크기에 따라 다름 |

> **참고**: 실제 성능은 워크로드 특성, 하드웨어 및 설정에 따라 다릅니다.

---

## typed_thread_pool

### 개요

**헤더**: `#include <kcenon/thread/typed_thread_pool.h>`

**설명**: 타입 안전 스레드 풀 (3.8배 성능 향상)

**주요 기능**:
- 컴파일 타임 타입 안전성
- 자동 타입 추론
- 커스텀 처리 함수
- 적응형 큐 관리

### 생성 및 사용

```cpp
#include <kcenon/thread/typed_thread_pool.h>

using namespace kcenon::thread;

// int 타입 태스크 처리용 스레드 풀
typed_thread_pool<int> pool(4);

// 처리 함수 설정
pool.set_process_function([](int value) {
    std::cout << "처리 중: " << value << std::endl;
    return value * 2;
});

// 타입 안전 태스크 추가
pool.enqueue(10);
pool.enqueue(20);
pool.enqueue(30);

// 시작
pool.start();
```

### 핵심 메서드

#### `enqueue()`

```cpp
template<typename T>
void enqueue(T&& item);
```

**설명**: 타입 안전 태스크 추가

#### `set_process_function()`

```cpp
void set_process_function(std::function<void(T)> func);
```

**설명**: 태스크 처리 함수 설정

#### `start()` / `stop()`

```cpp
void start();
void stop();
```

**설명**: 스레드 풀 시작/정지

### 성능 특성

| 메트릭 | 값 | 비고 |
|--------|-------|-------|
| 처리량 | 980K ops/sec | 타입 안전 |
| 지연시간 (p50) | 1.0 μs | 큐 오버헤드 |
| 메모리 오버헤드 | +10% vs 일반 | 타입 메타데이터 |

---

## Queue Factory

### queue_factory

**헤더**: `#include <kcenon/thread/queue/queue_factory.h>`

**설명**: 요구사항에 따라 큐 인스턴스를 생성하는 팩토리 유틸리티

**주요 기능**:
- 표준, 락프리, 적응형 큐 생성 편의 메서드
- 요구사항 기반 큐 자동 선택
- 환경 최적화 자동 선택
- 컴파일 타임 큐 타입 선택자

#### 사용 예시

```cpp
#include <kcenon/thread/queue/queue_factory.h>

using namespace kcenon::thread;

// 편의 팩토리 메서드
auto standard = queue_factory::create_standard_queue();   // job_queue
auto lockfree = queue_factory::create_lockfree_queue();   // lockfree_job_queue
auto adaptive = queue_factory::create_adaptive_queue();   // adaptive_job_queue

// 요구사항 기반 생성
queue_factory::requirements reqs;
reqs.need_exact_size = true;    // 정확한 size() 필요
reqs.need_blocking_wait = true; // 블로킹 dequeue 필요
auto queue = queue_factory::create_for_requirements(reqs);
// 정확도 요구로 인해 job_queue 반환

// 환경 최적화 생성
auto optimal = queue_factory::create_optimal();

// 컴파일 타임 타입 선택
accurate_queue_t accurate;   // job_queue
fast_queue_t fast;           // lockfree_job_queue
balanced_queue_t balanced;   // adaptive_job_queue
```

#### 핵심 메서드

```cpp
static auto create_standard_queue() -> std::shared_ptr<job_queue>;
static auto create_lockfree_queue() -> std::unique_ptr<lockfree_job_queue>;
static auto create_adaptive_queue(policy p = policy::balanced)
    -> std::unique_ptr<adaptive_job_queue>;

static auto create_for_requirements(const requirements& reqs)
    -> std::unique_ptr<scheduler_interface>;
static auto create_optimal() -> std::unique_ptr<scheduler_interface>;
```

#### 타입 별칭

| 별칭 | 대상 타입 | 사용 사례 |
|------|-----------|-----------|
| `accurate_queue_t` | `job_queue` | 정확도 우선 |
| `fast_queue_t` | `lockfree_job_queue` | 성능 우선 |
| `balanced_queue_t` | `adaptive_job_queue` | 균형 / 적응형 |

---

## Concurrent 큐

### concurrent_queue

**헤더**: `#include <kcenon/thread/concurrent/concurrent_queue.h>`

**네임스페이스**: `kcenon::thread::detail`

**설명**: 블로킹 대기를 지원하는 스레드 안전 MPMC 큐 (내부 구현)

**알고리즘**: 분리된 head/tail 뮤텍스를 사용하는 세밀한 잠금

> **참고**: 이것은 `detail::` 네임스페이스의 내부 구현입니다.
> 공개 API로는 `adaptive_job_queue` 또는 `job_queue`를 사용하세요.
> 기존 `lockfree_queue<T>` 별칭은 오해의 소지가 있는 이름으로 인해 deprecated되었습니다
> (lock-free 알고리즘이 아닌 세밀한 잠금 사용).

**주요 기능**:
- 다중 프로듀서/컨슈머의 스레드 안전한 동시 접근
- 타임아웃을 지원하는 블로킹 대기
- 이동 생성 가능한 모든 타입에서 동작
- enqueue와 dequeue 작업 간 낮은 경합

#### 사용 예시

```cpp
#include <kcenon/thread/concurrent/concurrent_queue.h>

using namespace kcenon::thread::detail;

concurrent_queue<std::string> queue;

// 프로듀서 스레드
std::thread producer([&queue]() {
    queue.enqueue("message");
});

// 컨슈머 스레드 (논블로킹)
std::thread consumer([&queue]() {
    if (auto value = queue.try_dequeue()) {
        process(*value);
    }
});

// 컨슈머 스레드 (타임아웃 블로킹)
if (auto value = queue.wait_dequeue(std::chrono::milliseconds{100})) {
    process(*value);
}
```

#### 핵심 메서드

```cpp
void enqueue(T value);                              // 큐에 추가
std::optional<T> try_dequeue();                     // 논블로킹 제거
std::optional<T> wait_dequeue(duration timeout);    // 타임아웃 블로킹 제거
size_t size() const;                                // 현재 크기 (근사값)
bool empty() const;                                 // 비어있는지 확인
void shutdown();                                    // 종료 신호
```

---

### adaptive_job_queue

**헤더**: `#include <kcenon/thread/queue/adaptive_job_queue.h>`

**설명**: 뮤텍스 모드와 Lock-free 모드를 자동 전환하는 적응형 큐

**알고리즘**: 정책 기반 동적 모드 전환

**주요 기능**:
- 뮤텍스 기반 및 Lock-free 큐 구현을 래핑
- 다중 선택 정책 (정확도, 성능, 균형, 수동)
- 임시 정확도 모드를 위한 RAII 가드
- 데이터 마이그레이션과 함께 스레드 안전한 모드 전환

#### 사용 예시

```cpp
#include <kcenon/thread/queue/adaptive_job_queue.h>

using namespace kcenon::thread;

// 적응형 큐 생성 (기본값: balanced 정책)
auto queue = std::make_unique<adaptive_job_queue>();

// 일반 큐처럼 사용
queue->enqueue(std::make_unique<my_job>());
auto job = queue->dequeue();

// 임시로 정확도 요구
{
    auto guard = queue->require_accuracy();
    size_t exact = queue->size();  // 이제 정확한 값 보장
}

// 특정 정책으로 생성
auto perf_queue = std::make_unique<adaptive_job_queue>(
    adaptive_job_queue::policy::performance_first
);
```

#### 정책

| 정책 | 설명 |
|------|------|
| `accuracy_first` | 항상 뮤텍스 모드 사용 |
| `performance_first` | 항상 Lock-free 모드 사용 |
| `balanced` | 사용량에 따라 자동 전환 |
| `manual` | 사용자가 모드 제어 |

#### 핵심 메서드

```cpp
auto enqueue(std::unique_ptr<job>&& j) -> common::VoidResult;
auto dequeue() -> std::unique_ptr<job>;
size_t size() const;
bool empty() const;
auto require_accuracy() -> accuracy_guard;  // 정확한 크기를 위한 RAII 가드
void set_mode(mode m);                      // 모드 전환 (manual 정책만)
mode current_mode() const;                  // 현재 모드 조회
```

---

## 동기화 프리미티브

### safe_hazard_pointer

**헤더**: `#include <kcenon/thread/core/safe_hazard_pointer.h>`

**설명**: Lock-free 데이터 구조를 위한 스레드 안전 해저드 포인터 구현

**주요 기능**:
- ARM 및 약한 메모리 모델 아키텍처를 위한 명시적 메모리 순서
- 자동 등록이 있는 스레드별 해저드 포인터 레코드
- 설정 가능한 임계값을 사용한 지연 회수
- 적절한 동기화를 통한 스레드 안전

> **참고**: 레거시 `hazard_pointer.h`는 메모리 순서 문제(TICKET-002)로 인해 더 이상 사용되지 않습니다.
> 대신 `safe_hazard_pointer.h` 또는 `atomic_shared_ptr.h`를 사용하세요.

#### 사용 예시

```cpp
#include <kcenon/thread/core/safe_hazard_pointer.h>

using namespace kcenon::thread;

// 해저드 포인터 도메인 생성
safe_hazard_pointer_domain<Node> hp_domain;

// 레코드 획득
auto* record = hp_domain.acquire();

// 포인터 보호 (기본값: 슬롯 0)
Node* node = shared_head.load();
record->protect(node);

// 노드를 안전하게 사용 - 다른 스레드가 회수하지 않음
process(node);

// 완료 시 보호 해제
record->clear();

// 지연 회수를 위해 노드 퇴역
hp_domain.retire(old_node);
```

---

### scoped_lock_guard

**헤더**: `#include <kcenon/thread/core/sync_primitives.h>`

**설명**: 선택적 타임아웃을 지원하는 RAII 기반 스코프 락 가드

**주요 기능**:
- 자동 락 획득 및 해제
- 타이밍 뮤텍스를 위한 선택적 타임아웃
- 예외 안전 락 관리

#### 사용 예시

```cpp
#include <kcenon/thread/core/sync_primitives.h>

using namespace kcenon::thread::sync;

std::mutex mtx;

// 기본 사용
{
    scoped_lock_guard<std::mutex> guard(mtx);
    // 크리티컬 섹션
}

// 타임아웃 사용 (timed_mutex용)
std::timed_mutex timed_mtx;
{
    scoped_lock_guard<std::timed_mutex> guard(
        timed_mtx, std::chrono::milliseconds{100}
    );
    if (guard.owns_lock()) {
        // 락 획득됨
    }
}
```

---

### atomic_shared_ptr

**헤더**: `#include <kcenon/thread/core/atomic_shared_ptr.h>`

**설명**: shared_ptr에 대한 스레드 안전 원자적 연산 (해저드 포인터 대안)

**주요 기능**:
- shared_ptr에 대한 Lock-free 원자적 load/store/exchange
- 해저드 포인터보다 간단한 API
- 표준 shared_ptr과 호환

#### 사용 예시

```cpp
#include <kcenon/thread/core/atomic_shared_ptr.h>

using namespace kcenon::thread;

atomic_shared_ptr<Node> shared_node;

// 원자적 저장
shared_node.store(std::make_shared<Node>());

// 원자적 로드
auto node = shared_node.load();

// 원자적 교환
auto old = shared_node.exchange(std::make_shared<Node>());
```

---

## 성능 비교

### 큐 성능 비교

| 큐 타입 | 설명 | 사용 사례 |
|---------|------|----------|
| **job_queue** | 뮤텍스 기반, 정확한 크기 | 정확한 크기가 중요할 때 |
| **lockfree_job_queue** | Lock-free MPMC | 고처리량 태스크 큐 |
| **concurrent_queue<T>** | 블로킹 대기 지원 스레드 안전 큐 | 일반 MPMC 사용 사례 |
| **adaptive_job_queue** | 모드 자동 전환 | 가변 부하 시스템 |

> **참고**: 실제 성능은 워크로드 특성과 하드웨어에 따라 다릅니다.

### 스레드 풀 비교

| 풀 타입 | 타입 안전 | 사용 사례 |
|---------|-----------|----------|
| **thread_pool** | 런타임 | 범용 태스크 실행 |
| **typed_thread_pool_t** | 컴파일 타임 | 우선순위 기반 작업 스케줄링 |

---

## 사용 예시

### 기본 사용

```cpp
#include <kcenon/thread/thread_pool.h>

using namespace kcenon::thread;

int main() {
    // 4개의 워커 스레드로 스레드 풀 생성
    thread_pool pool(4);

    // 태스크 추가
    auto future = pool.enqueue([]() {
        return 42;
    });

    // 결과 대기
    int result = future.get();
    std::cout << "결과: " << result << std::endl;

    return 0;
}
```

### 타입 안전 스레드 풀

```cpp
#include <kcenon/thread/typed_thread_pool.h>

using namespace kcenon::thread;

int main() {
    // int 타입 태스크 처리용 스레드 풀
    typed_thread_pool<int> pool(4);

    // 타입 안전 태스크 추가
    pool.enqueue(10);
    pool.enqueue(20);
    pool.enqueue(30);

    // 태스크 처리 함수 등록
    pool.set_process_function([](int value) {
        std::cout << "처리 중: " << value << std::endl;
    });

    pool.start();

    // 처리 대기
    std::this_thread::sleep_for(std::chrono::seconds(1));

    pool.stop();

    return 0;
}
```

### 적응형 락프리 큐

```cpp
#include <kcenon/thread/queue/adaptive_job_queue.h>

using namespace kcenon::thread;

int main() {
    // 내부 256슬롯 세그먼트 FAAArrayQueue (detail::lockfree_job_queue) 사용
    adaptive_job_queue queue(adaptive_job_queue::policy::performance_first);

    queue.enqueue(std::make_unique<callback_job>([] {
        return common::ok();
    }));

    if (auto res = queue.dequeue(); res.is_ok()) {
        (void)res.value()->do_work();
    }

    return 0;
}
```

---

## Diagnostics API

### 개요

**헤더**: `#include <kcenon/thread/diagnostics.h>`

**설명**: 스레드 풀 모니터링, 헬스 체크 및 이벤트 추적을 위한 진단 API

**주요 기능**:
- 스레드 덤프 생성
- 작업 검사 및 추적
- 병목 현상 감지
- 헬스 체크 통합 (Kubernetes, Prometheus 호환)
- 리스너 기반 이벤트 추적

### 빠른 시작

```cpp
#include <kcenon/thread/thread_pool.h>
#include <kcenon/thread/diagnostics.h>

using namespace kcenon::thread;
using namespace kcenon::thread::diagnostics;

auto pool = std::make_shared<thread_pool>("MyPool");
pool->start();

auto& diag = pool->diagnostics();

auto health = diag.health_check();
if (!health.is_operational()) {
    std::cerr << health.to_json() << std::endl;
}

std::cout << diag.format_thread_dump() << std::endl;

auto report = diag.detect_bottlenecks();
if (report.has_bottleneck) {
    std::cerr << report.to_string() << std::endl;
}
```

#### 헬스 상태

| 상태 | HTTP 코드 | 설명 |
|------|-----------|------|
| `healthy` | 200 | 모든 컴포넌트 정상 작동 |
| `degraded` | 200 | 작동 중이나 용량 감소 |
| `unhealthy` | 503 | 작동 불가 |
| `unknown` | 503 | 상태를 확인할 수 없음 |

#### 병목 유형

| 유형 | 설명 |
|------|------|
| `queue_full` | 큐 용량 포화 |
| `slow_consumer` | 워커 처리 속도 부족 |
| `worker_starvation` | 워커 수 부족 |
| `lock_contention` | 높은 뮤텍스 대기 시간 |
| `uneven_distribution` | 작업 불균등 분배 |
| `memory_pressure` | 과도한 메모리 사용 |

### 내보내기 형식 및 오버헤드

```cpp
std::cout << pool->diagnostics().to_json() << std::endl;
std::cout << pool->diagnostics().to_string() << std::endl;
std::cout << pool->diagnostics().to_prometheus() << std::endl;
```

| 연산 | 오버헤드 | 비고 |
|------|----------|------|
| `health_check()` | ~15 μs | 전체 헬스 평가 |
| `is_healthy()` | ~50 ns | 빠른 상태 확인 |
| `detect_bottlenecks()` | ~3 μs | 전체 병목 분석 |
| `dump_thread_states()` | ~5 μs | O(n) 워커 수 비례 |
| 이벤트 기록 (활성화) | ~250 ns | 이벤트당 |
| 이벤트 기록 (비활성화) | ~12 ns | 무시 가능한 수준 |

---

## 마이그레이션 가이드

### v2.x에서 v3.0으로

**변경사항**:
- `common_system` Result/Error 타입으로 마이그레이션
- 레거시 `thread::result<T>` 및 `thread::error` 타입 제거
- `hazard_pointer.h` 폐기 (`safe_hazard_pointer.h` 사용)
- 안정적인 umbrella 헤더 추가 (`<kcenon/thread/thread_pool.h>`)
- `shared_interfaces.h` 제거 - `common_system` 인터페이스 사용

**마이그레이션 예시**:
```cpp
// v2.x - 레거시 include
#include <kcenon/thread/core/thread_pool.h>

// v3.0 - 안정적인 umbrella 헤더
#include <kcenon/thread/thread_pool.h>

// v2.x - thread-specific Result
thread::result<int> result = ...;

// v3.0 - common system Result
common::Result<int> result = ...;
```

---

## DAG Scheduler

### 개요

**헤더**: `#include <kcenon/thread/dag/dag_scheduler.h>`

**설명**: 의존성 관리를 갖춘 DAG 기반 작업 스케줄링

`dag_scheduler`는 의존성이 있는 작업들을 정의하고 위상 순서에 따라 의존성이 충족된 작업을 병렬로 실행합니다.

### dag_job & dag_job_builder

**헤더**: `#include <kcenon/thread/dag/dag_job.h>`, `#include <kcenon/thread/dag/dag_job_builder.h>`

| 타입 | 설명 |
|------|------|
| `job_id` | `std::uint64_t` 고유 식별자 |
| `INVALID_JOB_ID` | 유효하지 않은 작업 ID 상수 (0) |
| `dag_job_state` | 작업 상태: `pending`, `ready`, `running`, `completed`, `failed`, `cancelled`, `skipped` |

```cpp
#include <kcenon/thread/dag/dag_scheduler.h>
#include <kcenon/thread/dag/dag_job_builder.h>

using namespace kcenon::thread;

dag_scheduler scheduler(pool);

auto job_a = scheduler.add_job(
    dag_job_builder("job_a")
        .work([]() -> common::VoidResult { return common::ok(); })
        .build()
);

auto job_b = scheduler.add_job(
    dag_job_builder("job_b")
        .depends_on(job_a)
        .work([]() -> common::VoidResult { return common::ok(); })
        .build()
);

auto future = scheduler.execute_all();
auto result = future.get();
```

#### dag_job_builder 주요 메서드

| 메서드 | 설명 |
|--------|------|
| `work(callable)` | 작업 함수 설정 (`common::VoidResult` 반환) |
| `work_with_result<T>(callable)` | 반환 타입 `T`가 있는 작업 함수 설정 |
| `depends_on(job_id)` / `depends_on({ids...})` | 선행 의존성 추가 |
| `on_failure(callable)` | 실패 시 폴백 함수 설정 |
| `is_valid()` / `get_validation_error()` | 빌더 설정 검증 |
| `build()` / `reset()` | `dag_job` 생성 (자동 초기화되어 재사용 가능) |

---

## 작업 훔치기 덱 (Work-Stealing Deque)

### 개요

**헤더**: `#include <kcenon/thread/lockfree/work_stealing_deque.h>`

`work_stealing_deque` 클래스는 Chase-Lev 알고리즘을 기반으로 한 락프리 작업 훔치기 덱을 구현합니다. 소유자 스레드를 위한 효율적인 로컬 연산과 다른 스레드를 위한 동시 훔치기 기능을 제공합니다.

### 주요 기능

- **소유자 측 push/pop**: 캐시 지역성을 위한 LIFO 순서
- **도둑 측 steal**: 공정성을 위한 FIFO 순서
- **배치 훔치기**: 여러 항목을 한 번에 효율적으로 훔침
- **락프리 연산**: CAS 연산을 통한 적절한 메모리 순서
- **동적 크기 조정**: 가득 찰 때 자동 확장

### work_stealing_deque

```cpp
template<typename T>
class work_stealing_deque {
public:
    // 생성
    explicit work_stealing_deque(std::size_t log_initial_size = 5);

    // 소유자 연산 (단일 스레드)
    void push(T item);
    [[nodiscard]] std::optional<T> pop();

    // 도둑 연산 (멀티 스레드)
    [[nodiscard]] std::optional<T> steal();
    [[nodiscard]] std::vector<T> steal_batch(std::size_t max_count);

    // 조회
    [[nodiscard]] bool empty() const noexcept;
    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] std::size_t capacity() const noexcept;

    // 유지보수
    void cleanup_old_arrays();
};
```

### 스레드 안전성

| 메서드 | 스레드 안전성 |
|--------|--------------|
| `push()` | 소유자 스레드만 |
| `pop()` | 소유자 스레드만 |
| `steal()` | 모든 도둑 스레드 (동시 안전) |
| `steal_batch()` | 모든 도둑 스레드 (동시 안전) |
| `empty()`, `size()` | 모든 스레드 (근사값) |

### 사용 예제

```cpp
#include <kcenon/thread/lockfree/work_stealing_deque.h>
#include <thread>
#include <vector>

using namespace kcenon::thread::lockfree;

int main() {
    work_stealing_deque<int*> deque;
    std::vector<int> values(100);

    // 소유자가 작업을 푸시
    for (int i = 0; i < 100; ++i) {
        values[i] = i;
        deque.push(&values[i]);
    }

    // 도둑들이 배치로 작업을 훔침
    std::vector<std::thread> thieves;
    for (int t = 0; t < 4; ++t) {
        thieves.emplace_back([&]() {
            while (!deque.empty()) {
                // 한 번에 최대 4개 항목을 배치로 훔침
                auto batch = deque.steal_batch(4);
                for (auto* item : batch) {
                    // 훔친 항목 처리
                }
            }
        });
    }

    // 소유자도 로컬로 팝 가능 (LIFO)
    while (auto item = deque.pop()) {
        // 로컬 항목 처리
    }

    for (auto& t : thieves) {
        t.join();
    }

    return 0;
}
```

### 배치 훔치기

`steal_batch()` 메서드는 여러 항목을 효율적으로 훔칠 수 있습니다:

```cpp
// 최대 4개 항목을 원자적으로 훔침
auto batch = deque.steal_batch(4);

// 반환값:
// - 덱이 비어있거나 경합 시 빈 벡터
// - FIFO 순서로 최대 max_count개 항목
// - 요청보다 적은 항목을 반환할 수 있음
```

**배치 훔치기의 장점**:
- 경합 오버헤드 감소 (여러 CAS 대신 한 번의 CAS)
- 작업 전송을 위한 더 나은 캐시 효율성
- 높은 경합 상황에서 향상된 처리량

---

## NUMA 토폴로지

### 개요

**헤더**: `#include <kcenon/thread/stealing/numa_topology.h>`

`numa_topology` 클래스는 시스템의 NUMA(Non-Uniform Memory Access) 토폴로지 정보를 제공하여 멀티 소켓 시스템에서 성능 향상을 위한 NUMA 인식 태스크 스케줄링을 가능하게 합니다.

### 플랫폼 지원

| 플랫폼 | 지원 수준 | 감지 방법 |
|--------|----------|----------|
| Linux | 전체 지원 | /sys/devices/system/node |
| macOS | 폴백 | 단일 노드 토폴로지 |
| Windows | 폴백 | 단일 노드 토폴로지 |

### numa_node

```cpp
struct numa_node {
    int node_id;                    // NUMA 노드 식별자
    std::vector<int> cpu_ids;       // 이 노드에 속한 CPU들
    std::size_t memory_size_bytes;  // 이 노드의 총 메모리
};
```

### numa_topology

```cpp
class numa_topology {
public:
    // 감지
    [[nodiscard]] static auto detect() -> numa_topology;

    // 노드 쿼리
    [[nodiscard]] auto get_node_for_cpu(int cpu_id) const -> int;
    [[nodiscard]] auto get_distance(int node1, int node2) const -> int;
    [[nodiscard]] auto is_same_node(int cpu1, int cpu2) const -> bool;
    [[nodiscard]] auto is_numa_available() const -> bool;

    // 통계
    [[nodiscard]] auto node_count() const -> std::size_t;
    [[nodiscard]] auto cpu_count() const -> std::size_t;
    [[nodiscard]] auto get_nodes() const -> const std::vector<numa_node>&;
    [[nodiscard]] auto get_cpus_for_node(int node_id) const -> std::vector<int>;
};
```

### 사용 예시

```cpp
#include <kcenon/thread/stealing/numa_topology.h>
#include <iostream>

using namespace kcenon::thread;

int main() {
    // 시스템 NUMA 토폴로지 감지
    auto topology = numa_topology::detect();

    std::cout << "NUMA 노드: " << topology.node_count() << "\n";
    std::cout << "총 CPU: " << topology.cpu_count() << "\n";

    if (topology.is_numa_available()) {
        // 시스템에 여러 NUMA 노드가 있음
        for (const auto& node : topology.get_nodes()) {
            std::cout << "노드 " << node.node_id << ": "
                      << node.cpu_ids.size() << " CPU\n";
        }

        // CPU 로컬리티 확인
        int cpu1 = 0, cpu2 = 4;
        if (topology.is_same_node(cpu1, cpu2)) {
            std::cout << "CPU " << cpu1 << "과 " << cpu2
                      << "는 같은 NUMA 노드에 있음\n";
        }

        // 노드 간 거리 조회
        int dist = topology.get_distance(0, 1);
        std::cout << "노드 0과 1 사이 거리: " << dist << "\n";
    } else {
        std::cout << "단일 NUMA 노드 (UMA 시스템)\n";
    }

    return 0;
}
```

### 거리 값

`get_distance()` 메서드는 통신 비용의 상대적 측정값을 반환합니다:

| 거리 | 의미 |
|------|------|
| 10 | 로컬 (같은 노드) |
| 20-40 | 인접 노드 |
| 50+ | 원격 노드 |
| -1 | 유효하지 않은 노드 ID |

---

## 작업 훔치기 유틸리티

### 개요

작업 훔치기 유틸리티는 효율적인 작업 훔치기 스케줄러 구현을 위한 빌딩 블록을 제공합니다. 이 컴포넌트들은 백오프 전략과 워커 친화도 추적을 처리합니다.

### 백오프 전략

**헤더**: `#include <kcenon/thread/stealing/steal_backoff_strategy.h>`

#### steal_backoff_strategy

작업 훔치기 연산을 위한 다양한 백오프 전략을 정의합니다:

```cpp
enum class steal_backoff_strategy : std::uint8_t {
    fixed,           // 스틸 시도 간 고정 지연
    linear,          // 선형 증가: delay = initial * (attempt + 1)
    exponential,     // 지수 증가: delay = initial * 2^attempt
    adaptive_jitter  // 상관관계 방지를 위한 랜덤 지터가 포함된 지수 백오프
};
```

#### steal_backoff_config

백오프 동작 설정:

```cpp
struct steal_backoff_config {
    steal_backoff_strategy strategy = steal_backoff_strategy::exponential;
    std::chrono::microseconds initial_backoff{50};
    std::chrono::microseconds max_backoff{1000};
    double multiplier = 2.0;        // 지수 백오프 승수
    double jitter_factor = 0.5;     // 지터 범위 비율 (0.0 - 1.0)
};
```

#### backoff_calculator

전략에 따른 백오프 지연 계산:

```cpp
class backoff_calculator {
public:
    explicit backoff_calculator(steal_backoff_config config = {});

    // 주어진 시도 횟수에 대한 백오프 지연 계산
    [[nodiscard]] auto calculate(std::size_t attempt) -> std::chrono::microseconds;

    // 설정 접근
    [[nodiscard]] auto get_config() const -> const steal_backoff_config&;
    void set_config(steal_backoff_config config);
};
```

### 작업 친화도 추적기

**헤더**: `#include <kcenon/thread/stealing/work_affinity_tracker.h>`

`work_affinity_tracker`는 작업 훔치기 스케줄러에서 로컬리티 인식 희생자 선택을 위해 워커 간 협력 패턴을 추적합니다.

#### work_affinity_tracker

```cpp
class work_affinity_tracker {
public:
    // 생성
    explicit work_affinity_tracker(std::size_t worker_count,
                                   std::size_t history_size = 16);

    // 두 워커 간 협력 이벤트 기록
    void record_cooperation(std::size_t thief_id, std::size_t victim_id);

    // 두 워커 간 친화도 점수 조회 (대칭)
    [[nodiscard]] auto get_affinity(std::size_t worker_a,
                                    std::size_t worker_b) const -> double;

    // 친화도 내림차순으로 정렬된 선호 희생자 목록 조회
    [[nodiscard]] auto get_preferred_victims(std::size_t worker_id,
                                             std::size_t max_count) const
        -> std::vector<std::size_t>;

    // 모든 친화도 데이터 초기화
    void reset();

    // 통계
    [[nodiscard]] auto worker_count() const -> std::size_t;
    [[nodiscard]] auto history_size() const -> std::size_t;
    [[nodiscard]] auto total_cooperations() const -> std::uint64_t;
};
```

#### 사용 예시

```cpp
#include <kcenon/thread/stealing/work_affinity_tracker.h>

using namespace kcenon::thread;

int main() {
    // 8개 워커용 추적기 생성
    work_affinity_tracker tracker(8, 16);

    // 성공적인 스틸 기록: 워커 2가 워커 5로부터 훔침
    tracker.record_cooperation(2, 5);
    tracker.record_cooperation(2, 5);  // 또 다른 협력

    // 친화도 확인
    double affinity = tracker.get_affinity(2, 5);
    // 높은 값은 강한 협력 이력을 나타냄

    // 워커 2의 선호 희생자 조회
    auto victims = tracker.get_preferred_victims(2, 3);
    // 친화도순으로 정렬된 최대 3개 워커 반환

    return 0;
}
```

#### 스레드 안전성

- `record_cooperation()`: 스레드 안전, 원자적 연산 사용
- `get_affinity()`: 스레드 안전, 스냅샷 뷰
- `get_preferred_victims()`: 스레드 안전, 일관된 순위

#### 성능 특성

| 연산 | 복잡도 | 비고 |
|------|--------|------|
| `record_cooperation()` | O(1) | 원자적 증가 |
| `get_affinity()` | O(1) | 직접 조회 |
| `get_preferred_victims()` | O(n log n) | 친화도 정렬 |
| 메모리 사용량 | O(n²) | 상삼각 행렬 |

### NUMA 인식 Work Stealer

**헤더**: `#include <kcenon/thread/stealing/numa_work_stealer.h>`

`numa_work_stealer`는 향상된 희생자 선택 정책, 배치 스틸링, 종합 통계를 갖춘 NUMA 인식 작업 훔치기를 제공합니다.

#### enhanced_steal_policy

```cpp
enum class enhanced_steal_policy : std::uint8_t {
    random,           // 무작위 희생자 선택 (기준)
    round_robin,      // 순차적 희생자 선택 (결정적)
    adaptive,         // 큐 크기 기반 선택 (불균등 부하)
    numa_aware,       // 동일 NUMA 노드 워커 우선
    locality_aware,   // 최근 협력 이력이 있는 워커 우선
    hierarchical      // NUMA 노드 우선, 노드 내 무작위
};
```

#### enhanced_work_stealing_config & work_stealing_stats

```cpp
struct enhanced_work_stealing_config {
    bool enabled = false;
    enhanced_steal_policy policy = enhanced_steal_policy::adaptive;
    bool numa_aware = false;
    double numa_penalty_factor = 2.0;
    bool prefer_same_node = true;
    std::size_t min_steal_batch = 1;
    std::size_t max_steal_batch = 4;
    bool adaptive_batch_size = true;
    steal_backoff_strategy backoff_strategy = steal_backoff_strategy::exponential;
    std::chrono::microseconds initial_backoff{50};
    std::chrono::microseconds max_backoff{1000};
    bool track_locality = false;
    bool collect_statistics = false;

    static auto numa_optimized() -> enhanced_work_stealing_config;
    static auto locality_optimized() -> enhanced_work_stealing_config;
    static auto batch_optimized() -> enhanced_work_stealing_config;
    static auto hierarchical_numa() -> enhanced_work_stealing_config;
};
```

#### numa_work_stealer

```cpp
#include <kcenon/thread/stealing/numa_work_stealer.h>
#include <kcenon/thread/lockfree/work_stealing_deque.h>

using namespace kcenon::thread;

auto config = enhanced_work_stealing_config::numa_optimized();
numa_work_stealer stealer(4, deque_accessor, cpu_accessor, config);

if (auto* stolen = stealer.steal_for(0)) {
    // 단일 작업 처리
}

auto batch = stealer.steal_batch_for(0, 4);
auto stats = stealer.get_stats_snapshot();
```

---

## 참고사항

### 스레드 안전성

- **thread_pool**: 스레드 안전 (모든 메서드)
- **typed_thread_pool_t**: 스레드 안전 (모든 메서드)
- **concurrent_queue<T>**: 스레드 안전 (다중 프로듀서/컨슈머)
- **lockfree_job_queue**: 스레드 안전 (다중 프로듀서/컨슈머, 256슬롯 세그먼트 MPMC)
- **job_queue**: 스레드 안전 (뮤텍스 기반)
- **adaptive_job_queue**: 스레드 안전 (다중 프로듀서/컨슈머)
- **numa_topology**: 스레드 안전 (생성 후 불변)
- **numa_work_stealer**: 스레드 안전 (원자적 연산 사용)
- **work_stealing_stats**: 스레드 안전 (relaxed ordering 원자적 카운터)
- **work_affinity_tracker**: 스레드 안전 (원자적 연산)
- **backoff_calculator**: 인스턴스별 스레드 안전 (각 워커가 별도 인스턴스 사용)

### 권장사항

- **일반 태스크 처리**: `thread_pool` 사용 (권장)
- **우선순위 기반 스케줄링**: `typed_thread_pool_t` 사용
- **고처리량 큐**: `detail::lockfree_job_queue` 또는 `adaptive_job_queue(policy::performance_first)` 사용
- **범용 타입 큐**: `detail::concurrent_queue<T>` 사용
- **가변 부하**: `adaptive_job_queue` 사용
- **안전한 메모리 회수**: `safe_hazard_pointer` 또는 `atomic_shared_ptr` 사용

---

**작성일**: 2025-11-21
**업데이트**: 2026-12-20
**버전**: 2.0.0
**관리자**: kcenon@naver.com
