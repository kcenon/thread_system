---
doc_id: "THR-PROJ-013"
doc_title: "License Compatibility Analysis"
doc_version: "1.0.0"
doc_date: "2026-12-20"
doc_status: "Released"
project: "thread_system"
category: "PROJ"
---

# License Compatibility Analysis

> **SSOT**: This document is the single source of truth for **License Compatibility Analysis**.

> **Language:** [English](LICENSE_COMPATIBILITY.md) | **한국어**

## 프로젝트 라이선스
**thread-system**은 **Apache-2.0 WITH LLVM-exception** 하에 라이선스되며, 이는 허용적이고 대부분의 오픈 소스 라이선스와 호환됩니다.

## 의존성 라이선스 분석

### 핵심 의존성

| Package | License | Compatibility | Notes |
|---------|---------|---------------|-------|
| simdutf (5.2.5) | MIT OR Apache-2.0 | ✅ 호환 | 이중 허용 라이선스; v0.3.0(#560)에서 `libiconv` 대체 |
| kcenon-common-system | Apache-2.0 WITH LLVM-exception | ✅ 호환 | 필수 Tier 0 기반 의존성 |

> **참고**: 이 릴리스부터 `thread_system`은 C++20 `std::format`만 사용하며 외부 포매팅 라이브러리 및 LGPL 의존성이 없습니다.

### 테스팅 의존성

| Package | License | Compatibility | Notes |
|---------|---------|---------------|-------|
| gtest (1.17.0) | BSD-3-Clause | ✅ 호환 | BSD-3-Clause는 Apache-2.0 WITH LLVM-exception과 호환됨 |
| benchmark (1.9.5) | Apache-2.0 | ✅ 호환 | Apache-2.0은 Apache-2.0 WITH LLVM-exception과 호환됨 |

### 로깅 의존성

| Package | License | Compatibility | Notes |
|---------|---------|---------------|-------|
| spdlog (1.15.3, 개발/선택적) | MIT | ✅ 호환 | MIT는 Apache-2.0 WITH LLVM-exception과 호환됨 |

## 호환성 매트릭스

### Apache-2.0 WITH LLVM-exception (우리 프로젝트)
- **호환**: MIT, BSD, Apache 2.0, GPLv2 (LLVM exception 적용), GPLv3, LGPL (동적 링킹)
- **비호환**: 폐쇄형 바이너리 결합 시 강성 카피레프트(GPLv1, AGPL)
- **참고**: Apache-2.0 WITH LLVM-exception은 명시적 특허 부여를 제공하며 컴파일된 오브젝트 형태 임베딩 시 Apache-2.0 제4조(a)/(b)/(d) 귀속 의무를 면제하여 정적 링킹 및 GPLv2 호환성을 지원

### 라이선스 의무 요약

| License | Attribution Required | Share Alike | Patent Grant | Commercial Use |
|---------|---------------------|-------------|--------------|----------------|
| Apache-2.0 WITH LLVM-exception (우리 프로젝트) | ✅ (오브젝트 임베딩 시 면제) | ❌ | ✅ | ✅ |
| MIT OR Apache-2.0 (simdutf) | ✅ | ❌ | ✅ (Apache-2.0 선택 시) | ✅ |
| MIT (spdlog - 선택적) | ✅ | ❌ | ❌ | ✅ |
| BSD-3-Clause (gtest) | ✅ | ❌ | ❌ | ✅ |
| Apache-2.0 (benchmark) | ✅ | ❌ | ✅ | ✅ |

## 준수 요구사항

### 귀속 요구사항
모든 의존성은 배포되는 소프트웨어에 귀속을 요구합니다:

```
This software uses the following open source packages:

- simdutf (MIT OR Apache-2.0) - Copyright simdutf contributors
- gtest (BSD-3-Clause) - Copyright 2008, Google Inc.
- benchmark (Apache 2.0) - Copyright 2015 Google Inc.
- spdlog (MIT License, optional) - Copyright (c) 2016 Gabi Melman
```

### 배포 요구사항

#### 바이너리 배포
- 모든 의존성에 대한 라이선스 고지 포함 (`LICENSE-THIRD-PARTY` 및 `NOTICE` 참조)
- 카피레프트 소스 배포 의무 없음 (LGPL/GPL 의존성 없음)

#### 소스 배포
- 원본 라이선스 파일 포함
- 저작권 고지 유지

## 위험 평가

### 낮은 위험 ✅
- **이중 허용 라이선스** (`simdutf`: MIT OR Apache-2.0): 정적/동적 링킹 모두 완전히 호환
- **MIT 의존성** (spdlog - 선택적): 허용적 라이선스, Apache-2.0 WITH LLVM-exception과 호환
- **BSD 의존성** (gtest): 매우 허용적, Apache-2.0 WITH LLVM-exception과 호환
- **Apache 2.0 의존성** (benchmark): 특허 보호, 상업적으로 친화적

### 권장사항

1. **현재 설정**: 모든 의존성이 Apache-2.0 WITH LLVM-exception 라이선스와 호환됨
2. **정적/동적 링킹**: 카피레프트 의무 없이 두 링킹 방식 모두 허용됨
3. **귀속**: 포괄적인 라이선스 고지는 [LICENSE-THIRD-PARTY](../../LICENSE-THIRD-PARTY) 및 [NOTICE](../../NOTICE) 참조
4. **문서화**: 이 호환성 분석 유지

## 법적 검토

### 검토 상태
- ✅ **초기 검토**: 2025-09-13 완료
- ✅ **라이선스 스캔**: OSV/SBOM 워크플로우로 모든 의존성 스캔됨
- ✅ **호환성 확인**: 충돌 식별되지 않음
- ⏳ **법률 자문 검토**: 상업적 배포를 위해 권장됨

### 실행 항목
- [x] LGPL `libiconv`를 `simdutf` (`MIT OR Apache-2.0`)로 교체
- [x] 포괄적인 귀속 문서 작성 (LICENSE-THIRD-PARTY)
- [x] 라이선스 및 CVE 스캔 자동화 구축 (`.github/workflows/cve-scan.yml`, `.github/workflows/sbom.yml`)
- [ ] 분기별 라이선스 호환성 검토 일정 수립

## 대체 라이선스 전략

### 이중 라이선스 옵션
특정 하위 재배포 조건이 필요한 경우:
- 허용적인 `Apache-2.0 WITH LLVM-exception` 호환성 유지 (LLVM exception을 통한 GPLv2 호환성 포함)
- 모든 런타임 의존성을 허용 라이선스로 유지

### 의존성 대안
현재 모든 의존성(`simdutf`, `gtest`, `benchmark`, `spdlog`)이 허용적이며 상업적으로 안전합니다.

## 연락처 정보
**법적 질문**: 프로젝트 관리자에게 연락
**라이선스 준수 담당자**: Backend Developer
**마지막 검토 날짜**: 2026-12-20
**다음 검토 날짜**: 2027-03-20

---

*Last Updated: 2026-12-20*
