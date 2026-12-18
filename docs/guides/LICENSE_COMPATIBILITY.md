---
doc_id: "THR-PROJ-014"
doc_title: "License Compatibility Analysis"
doc_version: "1.0.0"
doc_date: "2026-04-04"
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
| libiconv | LGPL-2.1+ | ✅ Compatible | LGPL allows dynamic linking without copyleft obligations |

> **Note**: As of this release, thread_system uses C++20 `std::format` exclusively. No external formatting library dependency exists.

### Testing Dependencies

| Package | License | Compatibility | Notes |
|---------|---------|---------------|-------|
| gtest | BSD-3-Clause | ✅ Compatible | BSD is compatible with MIT |
| benchmark | Apache-2.0 | ✅ Compatible | Apache 2.0 is compatible with MIT |

### Logging Dependencies

| Package | License | Compatibility | Notes |
|---------|---------|---------------|-------|
| spdlog | MIT | ✅ Compatible | Identical license, no restrictions |

## Compatibility Matrix

### Apache-2.0 WITH LLVM-exception (Our Project)
- **Compatible with**: MIT, BSD, Apache 2.0, GPLv2 (via LLVM exception), GPLv3, LGPL (dynamic linking)
- **Incompatible with**: Strong copyleft for closed binaries (GPLv1, AGPL)
- **Notes**: Apache-2.0 WITH LLVM-exception provides an explicit patent grant and waives Apache-2.0 binary attribution/NOTICE requirements for compiled embedded object forms, supporting static linking and GPLv2 compatibility

### License Obligations Summary

| License | Attribution Required | Share Alike | Patent Grant | Commercial Use |
|---------|---------------------|-------------|--------------|----------------|
| Apache-2.0 WITH LLVM-exception (our project) | ✅ (waived for embedded object form) | ❌ | ✅ | ✅ |
| MIT (spdlog - optional) | ✅ | ❌ | ❌ | ✅ |
| BSD-3-Clause (gtest) | ✅ | ❌ | ❌ | ✅ |
| Apache-2.0 (benchmark) | ✅ | ❌ | ✅ | ✅ |
| LGPL-2.1+ (libiconv) | ✅ | ⚠️ (Dynamic only) | ❌ | ✅ |

## Compliance Requirements

### Attribution Requirements
All dependencies require attribution in distributed software:

```
This software uses the following open source packages:

- gtest (BSD-3-Clause) - Copyright 2008, Google Inc.
- benchmark (Apache 2.0) - Copyright 2015 Google Inc.
- spdlog (MIT License, optional) - Copyright (c) 2016 Gabi Melman
- libiconv (LGPL-2.1+) - Copyright (C) 1999-2003 Free Software Foundation, Inc.
```

### Distribution Requirements

#### Binary Distribution
- Include license notices for all dependencies
- Provide source code access for LGPL components (libiconv)
- No additional obligations for MIT/BSD/Apache components

#### Source Distribution
- Include original license files
- Maintain copyright notices
- Document any modifications to LGPL components

## Risk Assessment

### Low Risk ✅
- **MIT Dependencies** (spdlog - optional): Identical license, no conflicts
- **BSD Dependencies** (gtest): Very permissive, widely compatible
- **Apache 2.0 Dependencies** (benchmark): Patent protection, commercial friendly

### Medium Risk ⚠️
- **LGPL Dependencies** (libiconv): Requires dynamic linking to avoid copyleft
  - **Mitigation**: Use as shared library, don't statically link
  - **Alternative**: Consider using platform-native character conversion APIs

### Recommendations

1. **Current Setup**: All dependencies are compatible with Apache-2.0 WITH LLVM-exception
2. **Dynamic Linking**: CMake build-time check verifies libiconv is dynamically linked
3. **Attribution**: See LICENSE-THIRD-PARTY for comprehensive license notices
4. **Documentation**: Maintain this compatibility analysis

## Legal Review

### Review Status
- ✅ **Initial Review**: Completed 2025-09-13
- ✅ **License Scanning**: All dependencies scanned
- ✅ **Compatibility Check**: No conflicts identified
- ⏳ **Legal Counsel Review**: Recommended for commercial distribution

### Action Items
- [x] Verify libiconv dynamic linking in build system (CMake check added)
- [x] Create comprehensive attribution document (LICENSE-THIRD-PARTY)
- [ ] Establish license scanning automation
- [ ] Schedule quarterly license compatibility reviews

## Alternative Licensing Strategies

### Dual Licensing Option
If GPL compatibility becomes required:
- Consider dual licensing under MIT/GPL
- Allows integration with GPL projects
- Maintains commercial flexibility under MIT

### Dependency Alternatives
For stricter license requirements:
- **libiconv**: Use platform-native APIs or MIT-licensed alternatives
- **benchmark**: Consider MIT-licensed alternatives like Celero
- **Current setup recommended**: All current dependencies are business-friendly

## Contact Information
**Legal Questions**: Contact project maintainer  
**License Compliance Officer**: Backend Developer  
**Last Review Date**: 2026-03-06
**Next Review Date**: 2026-06-06
---

*Last Updated: 2026-03-06*
