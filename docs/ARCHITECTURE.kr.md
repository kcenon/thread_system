---
doc_id: "THR-ARCH-001"
doc_title: "thread_system 아키텍처"
doc_version: "2.0.0"
doc_date: "2026-12-20"
doc_status: "Released"
project: "thread_system"
category: "ARCH"
---

# thread_system 아키텍처

> **SSOT**: This document is the single source of truth for **thread_system 아키텍처**.

## 목차

1. [개요](#개요)
2. [시스템 구조](#시스템-구조)
3. [핵심 컴포넌트](#핵심-컴포넌트)
4. [동시성 모델](#동시성-모델)
5. [설계 원칙](#설계-원칙)
6. [성능 최적화](#성능-최적화)

---

## 개요

### 목적

thread_system은 고성능 멀티스레드 애플리케이션 개발을 위한 현대적인 C++ 스레드 관리 라이브러리입니다.

### 설계 목표

- **성능**: Lock-free 알고리즘을 활용한 최고 수준의 처리량
- **확장성**: 수십~수백 코어까지 선형 확장
- **사용성**: 직관적이고 타입 안전한 API
- **안정성**: 포괄적인 에러 처리 및 복구 메커니즘

---

## 시스템 구조

### 계층 구조

```
thread_system/
├── include/kcenon/thread/          # 공개 및 내부 헤더
│   ├── thread_pool.h               # 표준 thread_pool 통합 헤더
│   ├── typed_thread_pool.h         # typed_thread_pool 통합 헤더
│   ├── forward.h                   # 전방 선언
│   ├── core/                       # thread_base, thread_pool, job, job_queue,
│   │                               # safe_hazard_pointer, cancellation_token,
│   │                               # sync_primitives, service_registry
│   ├── queue/                      # adaptive_job_queue, queue_factory
│   ├── lockfree/                   # lockfree_job_queue (내부 세그먼트 MPMC),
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
│   ├── policies/                   # sync/bound/overflow 정책, policy_queue
│   ├── pool_policies/              # autoscaling, circuit_breaker, work_stealing 정책
│   ├── resilience/                 # protected_job
│   ├── di/                         # common::di service_registration
│   ├── concepts/                   # C++20 스레드 도메인 콘셉트
│   └── utils/                      # convert_string, span, formatter, when_helpers
└── src/                            # 컴파일 대상 라이브러리 및 C++20 모듈
    ├── core/                       # job_queue, thread_base, cancellation, hazard_pointer
    ├── impl/                       # thread_pool, thread_worker, typed_pool 구현
    ├── lockfree/                   # 256슬롯 세그먼트 FAAArrayQueue + segment_pool
    ├── queue/                      # adaptive_job_queue, queue_factory
    ├── dag/                        # DAG 스케줄러 구현
    ├── stealing/                   # NUMA 토폴로지 및 work stealer 구현
    ├── scaling/                    # 오토스케일러 백그라운드 모니터
    ├── diagnostics/                # 진단 및 병목 감지기
    ├── metrics/                    # 히스토그램 및 슬라이딩 윈도우 백엔드
    ├── pool_policies/              # 풀 정책 어댑터
    ├── resilience/                 # protected_job 구현
    ├── modules/                    # 선택적 C++20 모듈 유닛 (thread/core/queue.cppm)
    └── utils/                      # 문자열 변환 유틸리티
```

### 의존성 다이어그램

```
thread_system (Tier 1)
    │
    ├─ common_system (Tier 0: Result<T>, VoidResult, IExecutor, service_container)
    ├─ simdutf 5.2.5 (유니코드 트랜스코딩)
    └─ C++20 표준 라이브러리 (std::format, jthread, atomic, condition_variable)
```

---

## 핵심 컴포넌트

### 1. thread_base

**역할**: 모든 스레드 클래스의 기본 추상화

**주요 클래스**:
- `thread_base`: 스레드 라이프사이클 관리

**책임**:
- 스레드 시작/정지
- 상태 모니터링
- 조건 대기 메커니즘
- C++20 jthread 지원

**설계 패턴**:
- Template Method Pattern (lifecycle hooks)
- RAII (자동 정리)

---

### 2. thread_pool

**역할**: 작업 기반 스레드 풀 구현

**주요 클래스**:
- `thread_pool`: 고성능 작업 큐

**특징**:
- Work-stealing queue (작업 도둑 큐)
- Dynamic worker scaling (동적 워커 조정)
- Priority-based task execution (우선순위 기반)
- Future/Promise 패턴

**성능 (`ubuntu-24.04` CI, P0–P3 완료)**:
- Throughput: 3.05M–4.90M jobs/sec (`gbench_thread_pool`, 기준선 1.54M 대비); 세그먼트 락프리 MPMC 4–16스레드 11.20M–12.87M pairs/s
- Latency (P50): 0.27–0.35 μs 제출 지연 (`BM_EmptyJobSubmission/1` A/B 중앙값 241–325 ns)
- Scalability: 하드웨어 코어 수까지 선형에 가까운 확장성 ([BENCHMARKS.kr.md](BENCHMARKS.kr.md) 및 [BASELINE.md](performance/BASELINE.md) 참조)

---

### 3. typed_thread_pool

**역할**: 타입 안전 스레드 풀

**주요 클래스**:
- `typed_thread_pool<T>`: 특정 타입 작업 처리

**특징**:
- Compile-time type safety (컴파일 타임 타입 안전성)
- Automatic type deduction (자동 타입 추론)
- Custom process function (커스텀 처리 함수)

**사용 사례**:
- 데이터 파이프라인
- 이벤트 처리
- 스트림 프로세싱

---

### 4. Queue Implementations

#### `job_queue` (표준 뮤텍스 FIFO)

**알고리즘**: `condition_variable` 대기 및 선택적 `max_size` 제한을 갖춘 뮤텍스 보호 `std::deque`
**특징**: 정확한 `size()`, 원자적 `empty()`, 배치 enqueue/dequeue(`dequeue_batch_into`), `dequeue_wait_for()` 지원
**사용 사례**: `thread_pool` 워커 실행, 경계 기반 배압 제어, 저경합 워크로드 (Xeon 6975P-C 1T 기준 66.78M pairs/s)

#### `detail::lockfree_job_queue` (내부 세그먼트 MPMC)

**알고리즘**: 256슬롯 캐시라인 치환 세그먼트 FAAArrayQueue + 16-way 샤드 `segment_pool` + Safe Hazard Pointers (`#822`)
**성능**: 20.00M pairs/s (1T), 11.20M–12.87M pairs/s (4T–16T, Intel Xeon 6975P-C)
**사용 사례**: `adaptive_job_queue` 내부에서 사용하는 고경합 락프리 MPMC 큐

#### `adaptive_job_queue` (권장 공개 독립 실행 큐)

**알고리즘**: 정책 기반 동적 전환 (`accuracy_first`, `performance_first`, `balanced`, `manual`) 및 RAII `require_accuracy()` 가드
**성능**: `performance_first` 모드 4T–16T 기준 13.08M–14.29M pairs/s (Intel Xeon 6975P-C)
**사용 사례**: 정확한 뮤텍스 추적과 고경합 락프리 처리량 간 자동 전환이 필요한 가변 부하 시스템

---

### 5. DAG 스케줄러

**역할**: 의존성 인식 작업 오케스트레이션

**주요 클래스**:
- `dag_job`: 의존성 추적 및 상태 머신이 있는 작업
- `dag_job_builder`: 작업 생성을 위한 Fluent 빌더
- `dag_scheduler`: 순환 감지를 갖춘 위상 정렬 실행 엔진

**아키텍처**:
```
dag_scheduler
    │
    ├─ Dependency Graph (인접 리스트)
    ├─ Topological Sort (실행 순서)
    ├─ State Machine (pending → ready → running → completed/failed)
    └─ thread_pool (준비된 작업의 병렬 실행)
```

**설계 패턴**:
- Builder Pattern (`dag_job_builder`)
- State Machine (원자적 작업 상태 전환)
- Observer Pattern (상태/에러/완료 콜백)
- Strategy Pattern (실패 정책: fail_fast, continue_others, retry, fallback)

---

### 6. NUMA 인식 Work Stealing

**역할**: 지역성 최적화된 부하 분산

**주요 클래스**:
- `numa_topology`: 플랫폼별 NUMA 감지
- `numa_work_stealer`: 지역성 인식 대상 선택
- `enhanced_work_stealing_config`: 팩토리 메서드가 있는 설정

**아키텍처**:
```
numa_work_stealer
    │
    ├─ numa_topology (노드/CPU 매핑 감지)
    ├─ Steal Policy Engine (6가지 전략)
    ├─ Backoff Strategy (지수, 선형)
    ├─ work_affinity_tracker (지역성 이력)
    └─ work_stealing_stats (원자적 카운터)
```

**스레드 안전**: 모든 공개 메서드 스레드 안전; 통계는 업데이트에 relaxed ordering, 스냅샷에 acquire ordering 사용

---

### 7. 오토스케일링

**역할**: 동적 워커 풀 크기 조절

**주요 클래스**:
- `autoscaler`: 스케일링 결정을 내리는 모니터링 스레드
- `autoscaling_policy`: 임계값 기반 설정
- `scaling_metrics_sample`: 특정 시점 풀 메트릭

**아키텍처**:
```
autoscaler (모니터 스레드)
    │
    ├─ 메트릭 수집 → 샘플 집계 → 결정
    ├─ 쿨다운 확인 → 스케일 실행 → 대기
    └─ thread_pool (크기 조절 대상)
```

**설계 원칙**:
- 비대칭 스케일링 (빠른 확장, 느린 축소)
- OR 로직으로 스케일 업 (반응적), AND 로직으로 스케일 다운 (보수적)
- 쿨다운 기간으로 진동 방지

---

### 8. 진단 시스템

**역할**: 비침투적 관찰성

**주요 클래스**:
- `thread_pool_diagnostics`: 중앙 진단 API
- `health_status`: 다중 컴포넌트 건강 평가
- `bottleneck_report`: 권장 사항이 포함된 자동 병목 감지

**아키텍처**:
```
thread_pool_diagnostics
    │
    ├─ Health Check (컴포넌트별, HTTP 상태 코드)
    ├─ Bottleneck Detection (큐, 워커, 분배 분석)
    ├─ Thread Dump (워커별 상태 스냅샷)
    ├─ Event Tracing (리스너 패턴, 이벤트 이력)
    └─ Export (JSON, Prometheus, 사람이 읽을 수 있는 형식)
```

**통합 지점**: Kubernetes 프로브, Prometheus 스크래핑, JSON 대시보드

---

## 동시성 모델

### Work-Stealing 알고리즘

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

**장점**:
- Load balancing (부하 분산)
- Cache locality (캐시 지역성)
- Reduced contention (경합 감소)

### Task 라이프사이클

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./assets/diagrams/task-lifecycle-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="./assets/diagrams/task-lifecycle.svg">
  <img src="./assets/diagrams/task-lifecycle.svg" alt="thread_system 태스크 라이프사이클 상태 머신">
</picture>

---

## 설계 원칙

### 1. SOLID 원칙 적용

#### Single Responsibility
```cpp
// ✅ 단일 책임
class thread_pool {
    // 오직 스레드 풀 관리만 담당
};

class adaptive_job_queue {
    // 오직 적응형 동시성 큐 관리만 담당
};
```

#### Open/Closed
```cpp
// ✅ 확장에 열려있고 수정에 닫혀있음
template <typename T>
class typed_thread_pool : public thread_base {
    // 새로운 타입으로 확장 가능
};
```

#### Dependency Inversion
```cpp
// ✅ 인터페이스에 의존
class thread_pool_executor_adapter : public common::interfaces::IExecutor {
    // 구체 클래스가 아닌 인터페이스에 의존
};
```

### 2. Lock-Free 프로그래밍

**원칙**:
- Atomic operations (원자적 연산)
- Memory ordering (메모리 순서)
- ABA problem mitigation (ABA 문제 완화)

**구현**:
```cpp
// Safe Hazard Pointer를 사용한 안전한 메모리 재사용 (seq_cst protect/validate/scan)
class safe_hazard_pointer_record {
    std::array<std::atomic<void*>, 2> hazard_pointers_;
    // ABA 방지 및 지연 segment_pool 회수
};
```

### 3. Zero-Cost Abstraction

**목표**: 추상화 비용 제로

**구현**:
- Template metaprogramming
- Constexpr functions
- Inline optimization

---

## 성능 최적화

### 1. Cache 최적화

**기법**:
- False sharing 방지 (캐시 라인 패딩)
- Data locality 개선 (데이터 지역성)
- Prefetching (사전 캐싱)

```cpp
// False sharing 방지
struct alignas(64) WorkerThread {
    std::deque<task> queue;
    char padding[64 - sizeof(std::deque<task>)];
};
```

### 2. 동시성 최적화

**전략**:
- Lock-free 알고리즘 사용
- Fine-grained locking (세밀한 잠금)
- Read-write lock 활용

### 3. Memory Allocation

**전략**:
- Object pooling (객체 풀)
- Custom allocators (커스텀 할당자)
- Memory mapping (메모리 매핑)

---

## 확장성

### 수평 확장

**방법**:
- Worker thread 수 증가
- Work-stealing으로 부하 분산

**제약**:
- Contention at 32+ cores (32코어 이상에서 경합)
- NUMA 고려 필요

### 수직 확장

**방법**:
- Batch processing (배치 처리)
- Vectorization (벡터화)
- SIMD 활용

---

## 보안 고려사항

### Thread Safety

- **모든 공개 API**: 스레드 안전 보장
- **내부 구현**: Lock-free 또는 fine-grained locking

### Exception Safety

- **Strong guarantee**: 예외 발생 시 상태 복구
- **No-throw operations**: 중요 경로에서 예외 미발생

---

## 향후 개선 사항

- [ ] Coroutine 지원 (C++20)
- [ ] Execution policy 통합 (C++17)
- [x] NUMA-aware scheduling (구현 완료: `numa_topology`, `numa_work_stealer`)
- [x] DAG 기반 작업 스케줄링 (구현 완료: `dag_scheduler`, `dag_job_builder`)
- [x] 동적 오토스케일링 (구현 완료: `autoscaler`, `autoscaling_policy`)
- [x] 스레드 풀 진단 (구현 완료: `thread_pool_diagnostics`, 건강 검사, 병목 감지)
- [ ] GPU task offloading
- [ ] Heterogeneous computing support

---

## 에코시스템 의존성

`thread_system`은 14개 저장소 kcenon 에코시스템의 **Tier 1**에 위치하며 `common_system`(Tier 0) 위에 핵심 스레딩 프리미티브, DAG 스케줄링 및 락프리 MPMC 큐를 제공합니다.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./assets/diagrams/ecosystem-self-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="./assets/diagrams/ecosystem-self.svg">
  <img src="./assets/diagrams/ecosystem-self.svg" alt="thread_system이 강조된 kcenon 14개 저장소 에코시스템 토폴로지">
</picture>

> **에코시스템 참조**:
> [common_system](https://github.com/kcenon/common_system) — Tier 0: `IExecutor` 인터페이스, `Result<T>`
> [logger_system](https://github.com/kcenon/logger_system) — Tier 2: 비동기 로깅 (선택적 `thread_system`)
> [monitoring_system](https://github.com/kcenon/monitoring_system) — Tier 3: 메트릭 수집 (`thread_system` 필수)
> [network_system](https://github.com/kcenon/network_system) — Tier 4: Zero-Asio 전송 계층 (`thread_system` 필수)
> [ECOSYSTEM.md](ECOSYSTEM.md) — 전체 14개 저장소 의존성 표

## 참조

- [Intel TBB](https://software.intel.com/content/www/us/en/develop/tools/threading-building-blocks.html)
- [Folly](https://github.com/facebook/folly)
- [C++ Concurrency in Action](https://www.manning.com/books/c-plus-plus-concurrency-in-action)

---

**작성일**: 2026-12-20
**버전**: 2.0.0
**작성자**: kcenon@naver.com
