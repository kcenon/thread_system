# Versioning Policy

This document is the single source of truth (SSOT) for how `thread_system` is
versioned and released.

## Overview

`thread_system` follows [Semantic Versioning 2.0.0](https://semver.org/spec/v2.0.0/).

## Version Format

Given a version number `MAJOR.MINOR.PATCH`, increment the:

- **MAJOR** version for incompatible (breaking) public API changes
- **MINOR** version for backward-compatible new functionality
- **PATCH** version for backward-compatible bug fixes

## Where the Version Lives

The canonical version lives in the root [`VERSION`](VERSION) file (SSOT) under the
unified ecosystem `2.0.0` Minor-Lockstep / Patch-Independent policy. The top-level
[`CMakeLists.txt`](CMakeLists.txt) reads `VERSION`, strips any pre-release suffix,
and passes the core numeric version to `project(... VERSION ${PROJECT_VERSION})`.

The same version must be reflected in:

- [`VERSION`](VERSION) — authoritative single-line SemVer file (SSOT)
- [`CHANGELOG.md`](CHANGELOG.md) — a dated section per released version
- The git release tag (e.g., `v2.0.0`)
- The vcpkg manifest (`version-semver` field)
- [`Doxyfile`](Doxyfile) (`PROJECT_NUMBER`)

When bumping the version, update [`VERSION`](VERSION) first; all
other locations follow from it.

## Release Process

1. Update [`VERSION`](VERSION) to the target `X.Y.Z[-pre]`.
2. Move the relevant entries in [`CHANGELOG.md`](CHANGELOG.md) from
   `[Unreleased]` into a new dated `[X.Y.Z]` section.
3. Update `vcpkg.json` (`version-semver`, reset `port-version` to `0`) and `Doxyfile` (`PROJECT_NUMBER`).
4. Verify consistency with `python3 scripts/check_version_consistency.py --root . --require-semver-key --require-changelog`.
5. Promote `develop` to `main` via merge commit (Decision D2) and push an SSH-signed tag (`vX.Y.Z`) to trigger the release workflow.

## Pre-Release Versions

Pre-release builds use a SemVer suffix:

- `X.Y.Z-alpha.N` — alpha release
- `X.Y.Z-beta.N` — beta release
- `X.Y.Z-rc.N` — release candidate

## Compatibility Guarantees

- Within the same MAJOR version, the public API stays backward-compatible.
- Deprecated APIs are marked with `[[deprecated]]` and documented in
  [`CHANGELOG.md`](CHANGELOG.md) before removal in a subsequent MAJOR release.
- Internal implementation details (anything under a `detail::` namespace) are
  not part of the public API and may change in any release.

## Related Documents

- [`VERSION`](VERSION) — authoritative single-source-of-truth version file (SSOT)
- [`CMakeLists.txt`](CMakeLists.txt) — reads `VERSION` into `PROJECT_VERSION`
- [`CHANGELOG.md`](CHANGELOG.md) — record of all notable changes, following
  [Keep a Changelog](https://keepachangelog.com/en/1.1.0/)
