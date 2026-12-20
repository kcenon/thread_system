---
doc_id: "THR-PROJ-014"
doc_title: "License Compatibility Analysis"
doc_version: "1.0.0"
doc_date: "2026-12-20"
doc_status: "Released"
project: "thread_system"
category: "PROJ"
---

# License Compatibility Analysis

> **SSOT**: This document is the single source of truth for **License Compatibility Analysis**.

> **Language:** **English** | [한국어](LICENSE_COMPATIBILITY.kr.md)

## Project License
**thread-system** is licensed under the **Apache-2.0 WITH LLVM-exception** license, which is permissive and compatible with most open source licenses.

## Dependency License Analysis

### Core Dependencies

| Package | License | Compatibility | Notes |
|---------|---------|---------------|-------|
| simdutf (5.2.5) | MIT OR Apache-2.0 | ✅ Compatible | Dual permissive license; replaced `libiconv` (LGPL-2.1) in v0.3.0 (#560) |
| kcenon-common-system | Apache-2.0 WITH LLVM-exception | ✅ Compatible | Required Tier 0 foundation dependency |

> **Note**: As of this release, `thread_system` uses C++20 `std::format` exclusively (no external formatting library) and `simdutf` (no LGPL dependencies).

### Testing Dependencies

| Package | License | Compatibility | Notes |
|---------|---------|---------------|-------|
| gtest (1.17.0) | BSD-3-Clause | ✅ Compatible | BSD-3-Clause is compatible with Apache-2.0 WITH LLVM-exception |
| benchmark (1.9.5) | Apache-2.0 | ✅ Compatible | Apache-2.0 is compatible with Apache-2.0 WITH LLVM-exception |

### Logging Dependencies

| Package | License | Compatibility | Notes |
|---------|---------|---------------|-------|
| spdlog (1.15.3, dev/optional) | MIT | ✅ Compatible | MIT is compatible with Apache-2.0 WITH LLVM-exception |

## Compatibility Matrix

### Apache-2.0 WITH LLVM-exception (Our Project)
- **Compatible with**: MIT, BSD, Apache 2.0, GPLv2 (via LLVM exception), GPLv3, LGPL (dynamic linking)
- **Incompatible with**: Strong copyleft for closed binaries (GPLv1, AGPL)
- **Notes**: Apache-2.0 WITH LLVM-exception provides an explicit patent grant and waives Apache-2.0 binary attribution/NOTICE requirements for compiled embedded object forms, supporting static linking and GPLv2 compatibility

### License Obligations Summary

| License | Attribution Required | Share Alike | Patent Grant | Commercial Use |
|---------|---------------------|-------------|--------------|----------------|
| Apache-2.0 WITH LLVM-exception (our project) | ✅ (waived for embedded object form) | ❌ | ✅ | ✅ |
| MIT OR Apache-2.0 (simdutf) | ✅ | ❌ | ✅ (via Apache-2.0 option) | ✅ |
| MIT (spdlog - optional) | ✅ | ❌ | ❌ | ✅ |
| BSD-3-Clause (gtest) | ✅ | ❌ | ❌ | ✅ |
| Apache-2.0 (benchmark) | ✅ | ❌ | ✅ | ✅ |

## Compliance Requirements

### Attribution Requirements
All dependencies require attribution in distributed software:

```
This software uses the following open source packages:

- simdutf (MIT OR Apache-2.0) - Copyright simdutf contributors
- gtest (BSD-3-Clause) - Copyright 2008, Google Inc.
- benchmark (Apache 2.0) - Copyright 2015 Google Inc.
- spdlog (MIT License, optional) - Copyright (c) 2016 Gabi Melman
```

### Distribution Requirements

#### Binary Distribution
- Include license notices for all dependencies (see `LICENSE-THIRD-PARTY` and `NOTICE`)
- No copyleft source distribution obligations (no LGPL/GPL dependencies)

#### Source Distribution
- Include original license files
- Maintain copyright notices

## Risk Assessment

### Low Risk ✅
- **Dual Permissive Dependencies** (simdutf: MIT OR Apache-2.0): Fully compatible, static or dynamic linking
- **MIT Dependencies** (spdlog - optional): Permissive, compatible with Apache-2.0 WITH LLVM-exception
- **BSD Dependencies** (gtest): Very permissive, widely compatible with Apache-2.0 WITH LLVM-exception
- **Apache 2.0 Dependencies** (benchmark): Patent protection, commercial friendly

### Recommendations

1. **Current Setup**: All dependencies are compatible with Apache-2.0 WITH LLVM-exception
2. **Static or Dynamic Linking**: Both linking modes are permitted without copyleft obligations
3. **Attribution**: See [LICENSE-THIRD-PARTY](../../LICENSE-THIRD-PARTY) and [NOTICE](../../NOTICE) for comprehensive license notices
4. **Documentation**: Maintain this compatibility analysis

## Legal Review

### Review Status
- ✅ **Initial Review**: Completed 2025-09-13
- ✅ **License Scanning**: All dependencies scanned via OSV/SBOM workflows
- ✅ **Compatibility Check**: No conflicts identified
- ⏳ **Legal Counsel Review**: Recommended for commercial distribution

### Action Items
- [x] Replace LGPL `libiconv` with `simdutf` (`MIT OR Apache-2.0`)
- [x] Create comprehensive attribution document (LICENSE-THIRD-PARTY)
- [x] Establish license and CVE scanning automation (`.github/workflows/cve-scan.yml`, `.github/workflows/sbom.yml`)
- [ ] Schedule quarterly license compatibility reviews

## Alternative Licensing Strategies

### Dual Licensing Option
If specific downstream redistribution terms become required:
- Maintain permissive `Apache-2.0 WITH LLVM-exception` compatibility (including GPLv2 compatibility via LLVM exception)
- Ensure all runtime dependencies remain permissive

### Dependency Alternatives
All current dependencies (`simdutf`, `gtest`, `benchmark`, `spdlog`) are permissive and business-friendly.

## Contact Information
**Legal Questions**: Contact project maintainer  
**License Compliance Officer**: Backend Developer  
**Last Review Date**: 2026-12-20
**Next Review Date**: 2027-03-20
---

*Last Updated: 2026-12-20*
