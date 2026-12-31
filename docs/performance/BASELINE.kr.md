---
doc_id: "THR-PERF-010"
doc_title: "기준 성능 메트릭"
doc_version: "2.1.0"
doc_date: "2026-12-20"
doc_status: "Accepted"
project: "thread_system"
category: "PERF"
---

# 기준 성능 메트릭

> **SSOT**: 이 문서는 `thread_system`의 **기준 성능 메트릭** 단일 진실 공급원(SSOT)입니다.

> **Language:** [English](BASELINE.md) | **한국어**

**문서 버전**: 2.1
**최초 작성일**: 2025-10-07
**최종 업데이트**: 2026-12-20
**시스템**: thread_system
**목적**: 최적화 전 기준 성능(`origin/main`, 커밋 `3e90a0b4`)을 기록하고 P0–P3 단계별 최적화(`#812`–`#817`, PR `#819`–`#823`) 결과를 추적합니다.

---

## 요약 임계값 (Ubuntu 24.04 최적화 전 기준선)

- **기준 처리량 목표**: 1,537,891 jobs/초 (`origin/main` Ubuntu 24.04 CI의 `BM_JobThroughput/2/0`)
- **기준 지연시간 목표**: <0.43 us (`origin/main` Ubuntu 24.04 CI의 `BM_EmptyJobSubmission/1`)
- **회귀 임계값**: CPU 시간 5% 이상 저하 시 검토 대상; CI JSON 기준 데이터는 [`baseline-reference.json`](../../baseline-reference.json)에 저장됩니다.

---

## 테스트 환경

### 환경 A: Ubuntu 24.04 CI (`ubuntu-24.04`)
- **러너**: GitHub-hosted `ubuntu-24.04` (4 vCPU, x86_64)
- **컴파일러**: GCC 13 (`-O3 -DNDEBUG`, C++20)
- **기준 아티팩트 출처**: 워크플로우 실행 `50527595810` (`warmup_base.json`)에서 수집한 `origin/main` (`3e90a0b4`)

### 환경 B: Apple Silicon 로컬 (`darwin` / arm64)
- **하드웨어**: Apple Silicon (8코어, L1D 64 KiB, L1I 128 KiB, L2 4 MiB)
- **컴파일러**: AppleClang 21.0.0 (`-O3 -DNDEBUG`, C++20)
- **방법론**: `origin/main` (`3e90a0b4`) vs `perf/tier1-thread-optimizations` 격리 워크트리 비교 (최신 `common_system` 헤더 사용)

---

## 1. Ubuntu 24.04 기준선 (`origin/main`) 및 인터리브 A/B 비교

### 1.1 최적화 전 CPU 기준선 스냅샷 (`baseline-reference.json`)

최적화 전 전체 28개 케이스 기준선(`origin/main`, 커밋 `3e90a0b4`)은 [`baseline-reference.json`](../../baseline-reference.json)에 기록되어 있습니다.

| 벤치마크 | 기준 CPU 시간 (ns) | 기준 실제 시간 (ns) | 기준 Items/sec |
|---|---:|---:|---:|
| `BM_ThreadPoolCreation/1` | 891.14 | 891.22 | 1,122,153 |
| `BM_ThreadPoolCreation/2` | 1,025.03 | 1,025.04 | 975,579 |
| `BM_ThreadPoolCreation/4` | 1,315.67 | 1,315.69 | 760,069 |
| `BM_ThreadPoolCreation/8` | 1,931.63 | 1,931.67 | 517,698 |
| `BM_ThreadPoolCreation/16` | 3,246.20 | 3,246.29 | 308,053 |
| `BM_EmptyJobSubmission/1` | 420.55 | 423.62 | 2,377,835 |
| `BM_EmptyJobSubmission/2` | 743.51 | 783.00 | 1,344,969 |
| `BM_EmptyJobSubmission/4` | 799.31 | 914.20 | 1,251,080 |
| `BM_EmptyJobSubmission/8` | 1,092.29 | 1,544.91 | 915,505 |
| `BM_JobThroughput/1/0` | 470.85 | 474.76 | 627,619 |
| `BM_JobThroughput/2/0` | 460.49 | 489.40 | 1,537,891 |
| `BM_JobThroughput/4/0` | 1,136.37 | 1,263.56 | 879,998 |
| `BM_JobThroughput/8/0` | 1,578.50 | 2,080.98 | 633,514 |
| `BM_JobThroughput/8/1` | 1,021.47 | 1,387.31 | 977,715 |
| `BM_JobThroughput/8/10` | 351.90 | 1,057.37 | 940,493 |
| `BM_JobThroughput/8/100` | 279.53 | 726.40 | 91,399 |
| `BM_JobThroughput/8/1000` | 224.32 | 542.54 | 8,595 |
| `BM_BatchJobSubmission/4/10` | 4,823.57 | 5,398.54 | 2,073,153 |
| `BM_BatchJobSubmission/4/100` | 44,238.03 | 50,284.91 | 2,260,499 |
| `BM_BatchJobSubmission/4/1000` | 416,938.23 | 449,811.21 | 2,398,437 |
| `BM_BatchJobSubmission/8/10` | 4,399.42 | 6,392.95 | 2,273,026 |
| `BM_BatchJobSubmission/8/100` | 32,903.96 | 49,101.20 | 3,039,147 |
| `BM_BatchJobSubmission/8/1000` | 428,064.13 | 513,967.45 | 2,336,099 |
| `BM_ScalingEfficiency/1` | 4,408,253.21 | 4,408,491.59 | 2,268,472 |
| `BM_ScalingEfficiency/2` | 2,852,481.09 | 2,852,672.70 | 3,505,720 |
| `BM_ScalingEfficiency/4` | 592,841.66 | 611,103.00 | 16,867,910 |
| `BM_ScalingEfficiency/8` | 243,992.98 | 260,063.30 | 40,984,786 |
| `BM_ScalingEfficiency/16` | 61,518.75 | 124,380.40 | 162,552,073 |

참고: 단일 실행 `Performance Benchmarks` CI 작업은 이기종 클라우드 VM(예: AWS Xeon 6975P-C vs Azure Xeon Platinum 8573C)을 할당하므로 절대 CPU 시간은 `baseline-reference.json` 대비 편차가 발생합니다. 동일 러너 인터리브 A/B 테스트(`Performance Regression`, 섹션 1.2)가 호스트 분산을 제거합니다.

### 1.2 동일 러너 인터리브 5라운드 A/B 비교 (`ubuntu-24.04`, 커밋 `8c8debaa`)

`ubuntu-24.04`(4 vCPU, 5라운드 인터리브, Mann-Whitney U 검정) 워크플로우 실행 `50537558879`에서 측정되었습니다. 요약: **12건 개선**(`-12.1%`~`-45.8%`), **8건 중립/정상**, **3건 노이즈**, **1건** 4-vCPU 2배 과구독 엣지 케이스(`BM_JobThroughput/8/1`, 1 us busy-wait 작업을 수행하는 8개 워커가 4 vCPU에서 경합; 8코어 Apple Silicon에서는 `-51.40%`). `BM_ScalingEfficiency/[124]`는 타임드 루프 `PauseTiming()` 반복 인플레이션을 방지하기 위해 하드웨어 동시성 범위로 제한합니다.

| 벤치마크 | Base 중앙값 | Head 중앙값 | 변화율 | p-값 | CV (B / H) | 상태 |
|---|---:|---:|---:|---:|---:|---|
| `BM_ThreadPoolCreation/1` | 546.88 ns | 589.23 ns | +7.7% | 0.0122 | 0.1% / 0.5% | OK |
| `BM_ThreadPoolCreation/2` | 702.67 ns | 745.15 ns | +6.0% | 0.0122 | 0.4% / 0.8% | OK |
| `BM_ThreadPoolCreation/4` | 1.04 us | 1.06 us | +2.6% | 0.0122 | 0.7% / 0.4% | OK |
| `BM_ThreadPoolCreation/8` | 1.65 us | 1.60 us | -3.0% | 0.0122 | 1.0% / 0.6% | OK |
| `BM_ThreadPoolCreation/16` | 2.95 us | 2.87 us | -2.8% | 0.0122 | 0.8% / 0.4% | OK |
| `BM_EmptyJobSubmission/1` | 739.49 ns | 447.17 ns | -39.5% | 0.0122 | 11.9% / 12.7% | Faster |
| `BM_EmptyJobSubmission/2` | 823.34 ns | 873.37 ns | +6.1% | 0.4034 | 4.5% / 6.9% | OK |
| `BM_EmptyJobSubmission/4` | 1.56 us | 1.16 us | -25.3% | 0.0367 | 11.5% / 13.0% | Faster |
| `BM_EmptyJobSubmission/8` | 2.49 us | 2.19 us | -12.1% | 0.0216 | 7.7% / 3.9% | Faster |
| `BM_JobThroughput/1/0` | 695.55 ns | 531.97 ns | -23.5% | 0.0947 | 21.3% / 16.0% | Noisy |
| `BM_JobThroughput/2/0` | 846.50 ns | 863.82 ns | +2.0% | 0.4034 | 6.2% / 9.6% | OK |
| `BM_JobThroughput/4/0` | 1.39 us | 1.22 us | -12.1% | 0.0216 | 9.0% / 6.2% | Faster |
| `BM_JobThroughput/8/0` | 2.56 us | 2.25 us | -12.0% | 0.2101 | 14.7% / 3.4% | OK |
| `BM_JobThroughput/8/1` | 1.98 us | 2.80 us | +41.0% | 0.0122 | 6.8% / 2.7% | WARN (4-vCPU 과구독) |
| `BM_JobThroughput/8/10` | 1.43 us | 2.14 us | +50.2% | 0.0122 | 3.7% / 21.0% | Noisy |
| `BM_BatchJobSubmission/4/10` | 8.24 us | 6.81 us | -17.4% | 0.0122 | 1.7% / 1.8% | Faster |
| `BM_BatchJobSubmission/4/100` | 78.83 us | 56.54 us | -28.3% | 0.0122 | 9.4% / 0.5% | Faster |
| `BM_BatchJobSubmission/4/1000` | 763.94 us | 508.12 us | -33.5% | 0.0122 | 3.6% / 0.8% | Faster |
| `BM_BatchJobSubmission/8/10` | 11.63 us | 7.76 us | -33.3% | 0.0122 | 5.9% / 2.0% | Faster |
| `BM_BatchJobSubmission/8/100` | 81.07 us | 51.87 us | -36.0% | 0.0122 | 1.8% / 1.6% | Faster |
| `BM_BatchJobSubmission/8/1000` | 825.86 us | 447.81 us | -45.8% | 0.0122 | 1.5% / 1.6% | Faster |
| `BM_ScalingEfficiency/1` | 20.726 ms | 18.156 ms | -12.4% | 0.0122 | 0.3% / 0.6% | Faster |
| `BM_ScalingEfficiency/2` | 10.697 ms | 8.806 ms | -17.7% | 0.0122 | 2.3% / 1.9% | Faster |
| `BM_ScalingEfficiency/4` | 3.335 ms | 2.281 ms | -31.6% | 0.0601 | 17.6% / 31.0% | Noisy |

---

## 2. Apple Silicon 기준선 (`origin/main`) vs 개선 비교

### 2.1 스레드 풀 벤치마크 (`gbench_thread_pool`, 커밋 `8c8debaa`, CPU 시간은 낮을수록 좋음)

Apple Silicon에서 CI 스위트 24개 벤치마크가 모두 개선되었습니다(`-0.34%`~`-58.16%`).

| 벤치마크 | 기준 CPU (ns) | 개선 CPU (ns) | 변화율 | 기준 Items/sec | 개선 Items/sec |
|---|---:|---:|---:|---:|---:|
| `BM_ThreadPoolCreation/1` | 563.89 | 562.00 | -0.34% | 1,773,394 | 1,779,358 |
| `BM_ThreadPoolCreation/2` | 731.98 | 724.95 | -0.96% | 1,366,157 | 1,379,414 |
| `BM_ThreadPoolCreation/4` | 1,097.68 | 1,040.36 | -5.22% | 911,016 | 961,204 |
| `BM_ThreadPoolCreation/8` | 1,773.82 | 1,644.08 | -7.31% | 563,755 | 608,241 |
| `BM_ThreadPoolCreation/16` | 3,099.05 | 2,723.49 | -12.12% | 322,680 | 367,176 |
| `BM_EmptyJobSubmission/1` | 117.91 | 104.44 | -11.43% | 8,480,728 | 9,574,943 |
| `BM_EmptyJobSubmission/2` | 235.88 | 133.50 | -43.40% | 4,239,428 | 7,490,567 |
| `BM_EmptyJobSubmission/4` | 396.95 | 206.26 | -48.04% | 2,519,211 | 4,848,281 |
| `BM_EmptyJobSubmission/8` | 1,135.39 | 630.10 | -44.50% | 880,753 | 1,587,041 |
| `BM_JobThroughput/1/0` | 105.51 | 104.58 | -0.88% | 598,981 | 9,559,631 |
| `BM_JobThroughput/2/0` | 240.57 | 139.70 | -41.93% | 1,657,444 | 7,154,998 |
| `BM_JobThroughput/4/0` | 407.38 | 219.49 | -46.12% | 2,454,014 | 4,552,732 |
| `BM_JobThroughput/8/0` | 1,113.88 | 567.72 | -49.03% | 895,718 | 1,761,191 |
| `BM_JobThroughput/8/1` | 1,137.88 | 553.04 | -51.40% | 878,810 | 1,808,172 |
| `BM_JobThroughput/8/10` | 396.33 | 165.83 | -58.16% | 1,372,151 | 1,628,614 |
| `BM_BatchJobSubmission/4/10` | 1,601.84 | 1,044.82 | -34.77% | 6,242,822 | 9,571,066 |
| `BM_BatchJobSubmission/4/100` | 7,158.80 | 5,819.65 | -18.71% | 13,968,813 | 17,183,157 |
| `BM_BatchJobSubmission/4/1000` | 58,821.24 | 46,615.46 | -20.75% | 17,000,663 | 21,452,111 |
| `BM_BatchJobSubmission/8/10` | 5,014.61 | 2,696.51 | -46.23% | 1,994,174 | 3,708,499 |
| `BM_BatchJobSubmission/8/100` | 15,205.01 | 10,359.30 | -31.87% | 6,576,781 | 9,653,162 |
| `BM_BatchJobSubmission/8/1000` | 92,280.89 | 54,542.76 | -40.89% | 10,836,480 | 18,334,239 |
| `BM_ScalingEfficiency/1` | 14,447,500.00 | 11,090,461.54 | -23.24% | 692,161 | 901,676 |
| `BM_ScalingEfficiency/2` | 7,788,611.11 | 6,017,434.78 | -22.74% | 1,283,926 | 1,661,838 |
| `BM_ScalingEfficiency/4` | 588,286.20 | 280,063.16 | -52.39% | 16,998,529 | 35,706,232 |

### 2.2 큐 경합 벤치마크 (`queue_contention_benchmark`, 실제 시간은 낮을수록 좋음)

| 벤치마크 | 기준 실제 시간 (ns) | 개선 실제 시간 (ns) | 변화율 | 기준 Items/sec | 개선 Items/sec |
|---|---:|---:|---:|---:|---:|
| `mutex_queue` (1T) | 22.90 | 40.50 | +76.86% (1T 노이즈) | 43,671,293 | 24,692,193 |
| `mutex_queue` (4T) | 282.84 | 274.66 | -2.89% | 14,142,320 | 14,563,241 |
| `mutex_queue` (8T) | 740.81 | 723.79 | -2.30% | 10,799,049 | 11,052,931 |
| `mutex_queue` (16T) | 1,768.70 | 1,741.93 | -1.51% | 9,046,183 | 9,185,238 |
| `lockfree_queue` (1T) | 59.54 | 51.36 | -13.74% | 16,795,711 | 19,470,710 |
| `lockfree_queue` (4T) | 914.91 | 623.07 | -31.90% | 4,372,011 | 6,419,842 |
| `lockfree_queue` (8T) | 3,078.31 | 2,413.10 | -21.61% | 2,598,827 | 3,315,241 |
| `lockfree_queue` (16T) | 3,949.94 | 4,528.15 | +14.64% | 4,050,691 | 3,533,450 |
| `adaptive_queue_mutex_mode` (1T) | 41.32 | 74.67 | +80.70% (1T 노이즈) | 24,200,463 | 13,392,854 |
| `adaptive_queue_mutex_mode` (4T) | 547.21 | 305.89 | -44.10% | 7,309,765 | 13,076,752 |
| `adaptive_queue_mutex_mode` (8T) | 1,952.18 | 916.52 | -53.05% | 4,097,975 | 8,728,631 |
| `adaptive_queue_mutex_mode` (16T) | 4,259.38 | 2,074.67 | -51.29% | 3,756,417 | 7,712,083 |
| `adaptive_queue_lockfree_mode` (1T) | 73.96 | 71.34 | -3.54% | 13,521,302 | 14,017,739 |
| `adaptive_queue_lockfree_mode` (4T) | 917.64 | 704.00 | -23.28% | 4,359,031 | 5,681,843 |
| `adaptive_queue_lockfree_mode` (8T) | 3,469.63 | 3,028.74 | -12.71% | 2,305,724 | 2,641,360 |
| `adaptive_queue_lockfree_mode` (16T) | 4,510.08 | 3,038.35 | -32.63% | 3,547,612 | 5,266,021 |

참고: 3회 반복 평균 실행(`queue_contention_benchmark --benchmark_repetitions=3`)에서 단일 스레드 `mutex_queue`는 `21.6 ns` (`46.38M/s`) vs 기준선 `23.4 ns`, `adaptive_queue_mutex_mode`는 `22.1 ns` (`45.25M/s`) vs 기준선 `42.3 ns`로 측정되었습니다.

### 2.3 통합 성능 테스트 (`performance_tests`)

| 테스트 케이스 | 기준선 | 개선 후 | 변화율 |
|---|---:|---:|---:|
| `ThreadPoolPerformanceTest.ThroughputEmptyJobs` | 902,163 jobs/s | 1,645,483 jobs/s | +82.4% |
| `ThroughputBenchmark.ThroughputEmptyJobs` | 499,141 jobs/s | 586,702 jobs/s | +17.5% |
| `ThroughputBenchmark.QueueThroughput` | 10,025,906 jobs/s | 13,526,473 jobs/s | +34.9% |

---

### 2.4 종단간 풀, 생명주기 및 할당 포함 큐 기준선 (`#830`, Apple M4 Max)

에픽 `#826`의 `#827`–`#829` 적용 전 기준선으로 Apple M4 Max (14 물리/논리 코어, `Darwin 27.4.0 arm64`, `AppleClang 21.0.0.21000503`, `Release -O3 -DNDEBUG`)에서 측정한 수치입니다:

- **종단간 배치 처리량 (`BM_JobThroughputE2E`, 3회 반복 중앙값)**:
  - `1P/4W/0us`: `2.76 ms` (`3.62M/s`), `1P/8W/0us`: `2.56 ms` (`3.90M/s`), `4P/4W/0us`: `3.30 ms` (`3.03M/s`), `4P/8W/0us`: `3.59 ms` (`2.79M/s`), `8P/8W/0us`: `2.37 ms` (`4.23M/s`)
  - `1P/8W/1us`: `3.72 ms` (`2.69M/s`), `4P/8W/1us`: `4.54 ms` (`2.20M/s`), `8P/8W/1us`: `3.54 ms` (`2.82M/s`)
  - `1P/4W/10us`: `5.31 ms` (`376.5K/s`), `1P/8W/10us`: `2.70 ms` (`742.0K/s`), `8P/8W/10us`: `2.79 ms` (`716.9K/s`), `1P/8W/100us`: `2.59 ms` (`77.3K/s`)
- **스레드 풀 생명주기 (`BM_ThreadPoolLifecycle`, 3회 반복 중앙값)**: `1W` = `22.75 us`, `2W` = `37.95 us`, `4W` = `67.61 us`, `8W` = `140.05 us`, `16W` = `441.24 us`
- **할당 포함 큐 쌍 (`BM_AllocEnqueueThenDequeue`, 3회 반복 중앙값)**: `mutex_queue` `35.38M/s` (1T) / `6.49M/s` (4T) / `5.37M/s` (8T) / `10.19M/s` (16T); `lockfree_queue` `35.94M/s` (1T) / `13.69M/s` (4T) / `9.49M/s` (8T) / `8.47M/s` (16T); `adaptive_queue_lockfree_mode` `22.94M/s` (1T) / `17.79M/s` (4T) / `9.49M/s` (8T) / `8.37M/s` (16T)

---

## 벤치마크 실행 방법

```bash
cd thread_system
cmake -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_WITH_COMMON_SYSTEM=ON -DTHREAD_BUILD_BENCHMARKS=ON -DTHREAD_BUILD_EXTERNAL_BENCHMARKS=OFF -DBUILD_TESTING=OFF -DBUILD_INTEGRATION_TESTS=OFF
cmake --build build --target gbench_thread_pool queue_contention_benchmark -j
./build/bin/gbench_thread_pool --benchmark_format=json --benchmark_out=current.json --benchmark_min_time=0.1s
python3 scripts/benchmark_compare.py baseline-reference.json current.json
python3 scripts/check_performance_regression.py --current current.json --baseline baseline-reference.json --threshold 5.0 --output regression-report.md

# 선택적 동일 장비 외부 비교 (`oneTBB`, `Taskflow`, `BS::thread_pool`, `moodycamel::ConcurrentQueue`):
cmake -B build-ext -DCMAKE_BUILD_TYPE=Release -DKCENON_WITH_COMMON_SYSTEM=ON -DTHREAD_BUILD_BENCHMARKS=OFF -DTHREAD_BUILD_EXTERNAL_BENCHMARKS=ON
cmake --build build-ext --target pool_comparison_benchmark queue_comparison_benchmark -j
```

---

## 변경 이력

| 날짜 | 버전 | 변경 내용 | 영향 | 승인 |
|------|------|-----------|------|------|
| 2025-10-07 | 1.0 | 초기 기준선 템플릿 생성 | N/A | 초기 설정 |
| 2026-12-20 | 2.0 | `origin/main` 기준선(`3e90a0b4`)을 `baseline-reference.json`에 기록하고 Tier 1(`#807`/`#808`/`#809`) 비교 추가 | 기준선 확립 | 릴리스 검증 |
| 2026-12-20 | 2.1 | 단계별 최적화 로드맵 P0–P3 완료 (`#812`–`#817`, PR `#819`–`#822`, `develop` 동기화 `#823`) | 섹션 3 참조 | 인터리브 A/B CI |

---

## 3. 단계별 성능 최적화 로드맵 (P0–P3, 이슈 #812–#817)

#810 이후 회귀 분석에 따라 엄격한 5라운드 인터리브 A/B CI 게이트 아래 4개의 단계별 최적화 PR이 **의도치 않은 회귀 0건**으로 `main`에 병합되었습니다(`develop`은 PR `#823`으로 동기화):

- **Phase P0 (`#812`, `#813`, PR `#819`, 커밋 `eb678729`)**:
  - CI 벤치마크 빌드 플래그(`-O3 -DNDEBUG`, `--benchmark_repetitions=3 --benchmark_report_aggregates_only=true`) 정렬 및 `PauseTiming()` 내부로 `BM_ScalingEfficiency` 배치 준비 이동.
  - 스핀러 과구독 수정(`max_spinners = (worker_count <= 2 && hw_threads > worker_count) ? worker_count : 1`, `spin_count = 512`), 작업 보존형 체인 웨이크업(`check_notify_locked` + `pending_wakeups_`), 적응형 배치 디큐 크기 조정(`dequeue_batch_into`).
  - CI A/B (`ubuntu-24.04`, 5라운드): 비스케일링 21개 벤치마크 전체 회귀 0건 (`BM_EmptyJobSubmission/8` -83.8%, `BM_JobThroughput/8/0` -83.4%, `BM_JobThroughput/8/1` -80.2%, `BM_BatchJobSubmission/8/10` -49.9%, `BM_JobThroughput/4/0` -48.9%, `BM_EmptyJobSubmission/4` -48.4%, `BM_BatchJobSubmission/8/100` -17.8%, `BM_BatchJobSubmission/4/10` -16.3%); `BM_ScalingEfficiency/{1,2,4}` CV 0.2%/0.6%/1.0%.

- **Phase P1 (`#814`, `#815`, PR `#820`, 커밋 `2f173c93`)**:
  - 작성자 역할별 `MetricsBase`/`ThreadPoolMetrics` 패킹(`alignas(64)`), 에일리어싱 `shared_ptr`로 `basic_metrics_` 임베딩, 활성 진단 여부에 따른 `job::enqueue_time_` 조건부 기록, TLS ID 배치 처리, 지연 `diagnostics()` 초기화, 락프리 현재 작업 센티넬 CAS, `thread_base` 고속 연속 실행, 캐시라인 정렬 해저드 포인터 레코드, 32-way retired stripe, 16-way 샤드 락프리 `node_pool` + 부호 있는 `size_stripes_`.
  - CI A/B (`ubuntu-24.04`, 5라운드): 24개 벤치마크 중 회귀 0건, 개선 14건, 노이즈 0건, 중립 10건 (`BM_ThreadPoolCreation/1` -62.2%, `/2` -50.6%, `/4` -37.6%, `/8` -21.7%; `BM_JobThroughput/1/0` -17.8%; `BM_EmptyJobSubmission/1` -17.0%; `BM_BatchJobSubmission/8/1000` -15.9%).
  - 단독 `Performance Benchmark Report`: 처리량 3.63M jobs/s (기준 대비 +136.28%), 지연 P50 0.35 us (-19.58%), 8T/16T에서 `lockfree_queue`가 `mutex_queue` 추월(`511.11 ns` / `521.20 ns` vs `684.17 ns` / `710.81 ns`).

- **Phase P2 (`#816`, PR `#821`, 커밋 `23f51aaa`)**:
  - `aging_typed_job_queue_t`의 O(N) `std::find` 등록 해제를 `jobs_mutex_` 아래 O(1) 침습형 swap-and-pop으로 대체, `job_types`용 락리스 `std::array` 고속 큐 추가, 핫 패스 에이징 `dynamic_cast`를 가상 `job::is_aging_job()`으로 교체, `typed_thread_worker_t` 버스트 드레인 활성화, `steal_batch_into()` 및 이벤트 기반 `job_queue::dequeue_wait_for()` 추가.
  - CI A/B (`ubuntu-24.04`, 5라운드): `thread_pool` 24개 벤치마크 전체 회귀 0건; 단독 처리량 4.90M jobs/s (기준 대비 +218.51%), 지연 P50 0.27 us (-36.09%).

- **Phase P3 (`#817`, PR `#822`, 커밋 `af019a74`)**:
  - 노드 단위 `lockfree_job_queue`를 256슬롯 캐시라인 치환 세그먼트 FAAArrayQueue + `safe_hazard_pointer_domain::retire_pinned` 기반 16-way 샤드 `segment_pool`로 교체.
  - `thread_pool::submit()` 및 배치 `submit()`의 `std::function` 래퍼를 인라인 `typed_future_job` + 단일 `enqueue_batch()`로 교체, `callback_job` 저장소를 `std::variant`로 통합, `inline_callable_job` / `make_callable_job` 추가.
  - CI A/B (`ubuntu-24.04`, 5라운드): 24개 벤치마크 중 회귀 0건, 개선 3건, 노이즈 2건, 중립 19건 (`BM_EmptyJobSubmission/1` -13.2%, `BM_JobThroughput/1/0` -12.7%, `BM_JobThroughput/8/0` -11.7%).

### 3.1 누적 인터리브 A/B 요약 (P0–P3, `ubuntu-24.04`)

| 벤치마크 | P0 (`#819`) | P1 (`#820`) | P2 (`#821`) | P3 (`#822`) | 누적 변화율 | 가속 배율 |
|---|---:|---:|---:|---:|---:|---:|
| `BM_ThreadPoolCreation/1` | +1.0% | -62.2% | -0.4% | +2.2% | -61.2% | 2.58x |
| `BM_ThreadPoolCreation/2` | +1.8% | -50.6% | -0.6% | +1.0% | -49.5% | 1.98x |
| `BM_ThreadPoolCreation/4` | +2.0% | -37.6% | -1.5% | +0.1% | -37.1% | 1.59x |
| `BM_ThreadPoolCreation/8` | +1.8% | -21.7% | -0.0% | +0.9% | -18.8% | 1.23x |
| `BM_EmptyJobSubmission/1` | -14.7% | -17.0% | +11.3% | -13.2% | -31.6% | 1.46x |
| `BM_EmptyJobSubmission/4` | -48.4% | -2.2% | -4.4% | -8.3% | -55.7% | 2.26x |
| `BM_EmptyJobSubmission/8` | -83.8% | -8.4% | +0.5% | -9.8% | -86.5% | 7.43x |
| `BM_JobThroughput/1/0` | +0.7% | -17.8% | +15.2% | -12.7% | -16.7% | 1.20x |
| `BM_JobThroughput/4/0` | -48.9% | -9.8% | -0.7% | -8.4% | -57.9% | 2.38x |
| `BM_JobThroughput/8/0` | -83.4% | -8.3% | +0.1% | -11.7% | -86.6% | 7.45x |
| `BM_JobThroughput/8/1` | -80.2% | -7.2% | +2.7% | -2.1% | -81.5% | 5.42x |
| `BM_BatchJobSubmission/4/10` | -16.3% | -13.9% | -0.9% | -6.1% | -33.0% | 1.49x |
| `BM_BatchJobSubmission/8/10` | -49.9% | -11.3% | +1.6% | -9.5% | -59.3% | 2.45x |
| `BM_BatchJobSubmission/8/100` | -17.8% | -15.1% | +1.5% | -4.4% | -32.3% | 1.48x |
| `BM_BatchJobSubmission/8/1000` | -2.9% | -15.9% | -1.0% | -1.2% | -20.1% | 1.25x |

### 3.2 동일 CPU `queue_contention_benchmark` 요약

- **AMD EPYC 7763에서의 Phase P1 (PR `#819` -> PR `#820`)**: `lockfree_queue`는 1T에서 -11.1% (`54.36 -> 48.34 ns`), 4T에서 -29.2% (`755.42 -> 534.89 ns`), 8T에서 -30.8% (`738.59 -> 511.11 ns`), 16T에서 -32.5% (`772.21 -> 521.20 ns`) 개선되었습니다.
- **Intel Xeon 6975P-C에서의 Phase P3 (PR `#821` -> PR `#822`)**:

| 큐 변형 | 1T (시간 / 처리량) | 4T (시간 / 처리량) | 8T (시간 / 처리량) | 16T (시간 / 처리량) |
|---|---:|---:|---:|---:|
| `mutex_queue` (`job_queue`) | 14.97 ns (66.78M/s) | 839.50 ns (3.81M/s) | 951.10 ns (4.21M/s) | 966.57 ns (4.15M/s) |
| `lockfree_queue` (P2 Michael-Scott) | 81.27 ns (12.30M/s) | 1061.61 ns (3.76M/s) | 1064.84 ns (4.49M/s) | 1035.42 ns (4.58M/s) |
| `lockfree_queue` (P3 세그먼트) | 49.99 ns (20.00M/s) | 352.64 ns (11.20M/s) | 354.97 ns (12.35M/s) | 357.41 ns (12.87M/s) |
| `adaptive_queue_lockfree_mode` (P3) | 92.85 ns (10.77M/s) | 295.62 ns (13.47M/s) | 314.45 ns (13.08M/s) | 313.35 ns (14.29M/s) |
