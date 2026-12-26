#!/usr/bin/env python3
"""Validate single-source-of-truth (SSOT) SemVer consistency across a repo or workspace.

Checks root VERSION, CMakeLists.txt project(VERSION ...), vcpkg.json, Doxyfile,
optional CHANGELOG.md heading, and optional ecosystem-versions.json target.
Exit codes: 0 = pass, 1 = consistency violation(s), 2 = usage/invalid input.
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

SEMVER_RE = re.compile(
    r"^(?P<core>\d+\.\d+\.\d+)(?:-[0-9A-Za-z.-]+)?(?:\+[0-9A-Za-z.-]+)?$"
)
DOXYGEN_PLACEHOLDERS = {
    "@PROJECT_VERSION@",
    "@PROJECT_VERSION_FULL@",
    "${PROJECT_VERSION}",
    "@VERSION@",
}


def strip_cmake_comments(text: str) -> str:
    """Remove CMake bracket and line comments while keeping quoted strings."""
    text = re.sub(r"#\[(=*)\[.*?\]\1\]", "", text, flags=re.S)
    return re.sub(
        r'"(?:\\.|[^"\\])*"|#[^\n]*',
        lambda m: m[0] if m[0].startswith('"') else "",
        text,
    )


def extract_cmake_project_version(cmake_text: str) -> tuple[str | None, bool, str | None]:
    """Parse CMakeLists.txt for project(... VERSION ...) and VERSION-file read."""
    clean = strip_cmake_comments(cmake_text)
    reads_version_file = bool(
        re.search(r"\bfile\s*\(\s*(?:READ|STRINGS)\b[^)]*\bVERSION\b", clean, re.I | re.S)
    )
    pattern = re.compile(r"\bproject\s*\(", re.I)
    for match in pattern.finditer(clean):
        pos = match.end()
        depth, quoted, escaped = 1, False, False
        while pos < len(clean) and depth:
            ch = clean[pos]
            if escaped:
                escaped = False
            elif ch == "\\":
                escaped = True
            elif ch == '"':
                quoted = not quoted
            elif not quoted:
                depth += (ch == "(") - (ch == ")")
            pos += 1
        if depth:
            return None, reads_version_file, "CMakeLists.txt: unterminated project() call"
        body = clean[match.end() : pos - 1]
        tokens = re.findall(r'"(?:\\.|[^"\\])*"|[^\s()]+', body)
        tokens = [t[1:-1] if t.startswith('"') else t for t in tokens]
        upper = [t.upper() for t in tokens]
        if "VERSION" in upper:
            idx = upper.index("VERSION")
            if idx + 1 >= len(tokens):
                return None, reads_version_file, "CMakeLists.txt: project(VERSION) missing value"
            return tokens[idx + 1], reads_version_file, None
        return None, reads_version_file, "CMakeLists.txt: project() missing VERSION argument"
    return None, reads_version_file, "CMakeLists.txt: no project() call found"


def read_doxyfiles(root: Path) -> list[tuple[str, str]]:
    """Return list of (relpath, PROJECT_NUMBER) for existing Doxyfile candidates."""
    candidates = [
        root / "Doxyfile",
        root / "Doxyfile.in",
        root / "cmake" / "template" / "Doxyfile.in",
        root / "cmake" / "templates" / "Doxyfile.in",
    ]
    results = []
    for path in candidates:
        if not path.is_file():
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        pn = None
        for line in text.splitlines():
            m = re.match(r"^\s*PROJECT_NUMBER\s*=\s*(.*?)\s*$", line)
            if m:
                pn = m.group(1).strip().strip('"')
                break
        results.append((str(path.relative_to(root)), pn or ""))
    return results


def load_manifest(path: Path) -> dict:
    """Load and validate ci/ecosystem-versions.json."""
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        raise ValueError(f"manifest {path}: {exc}") from exc
    if not isinstance(data, dict) or data.get("schema_version") != 1:
        raise ValueError(f"manifest {path}: unsupported schema_version")
    repos = data.get("repositories")
    if not isinstance(repos, dict) or not repos:
        raise ValueError(f"manifest {path}: repositories map is missing or empty")
    return data


def check_repo(
    root: Path,
    *,
    require_semver_key: bool = False,
    require_changelog: bool = False,
    expected_version: str | None = None,
) -> dict:
    """Check version consistency for a single repository directory."""
    violations: list[str] = []
    version: str | None = None
    core: str | None = None

    version_path = root / "VERSION"
    if not version_path.is_file():
        violations.append("missing root VERSION file")
    else:
        raw_lines = [ln.strip() for ln in version_path.read_text(encoding="utf-8").splitlines() if ln.strip()]
        if len(raw_lines) != 1:
            violations.append(f"VERSION must contain exactly one non-empty line, found {len(raw_lines)}")
        else:
            version = raw_lines[0]
            m = SEMVER_RE.fullmatch(version)
            if not m:
                violations.append(f"VERSION '{version}' is not strict 3-part SemVer")
            else:
                core = m.group("core")

    if expected_version is not None and version is not None and version != expected_version:
        violations.append(f"VERSION '{version}' != manifest target '{expected_version}'")

    cmake_path = root / "CMakeLists.txt"
    cmake_ver = None
    if cmake_path.is_file():
        cmake_ver, reads_file, err = extract_cmake_project_version(
            cmake_path.read_text(encoding="utf-8", errors="replace")
        )
        if err:
            violations.append(err)
        elif cmake_ver is not None:
            if cmake_ver.startswith("${") or cmake_ver.startswith("$<"):
                if not reads_file:
                    violations.append(
                        f"CMakeLists.txt uses variable VERSION {cmake_ver} without reading root VERSION file"
                    )
            else:
                if not re.fullmatch(r"\d+\.\d+\.\d+", cmake_ver):
                    violations.append(
                        f"CMakeLists.txt project VERSION '{cmake_ver}' must be 3-part numeric X.Y.Z"
                    )
                elif core is not None and cmake_ver != core:
                    violations.append(
                        f"CMakeLists.txt project VERSION '{cmake_ver}' != VERSION core '{core}'"
                    )

    vcpkg_path = root / "vcpkg.json"
    vcpkg_ver = None
    if vcpkg_path.is_file():
        try:
            vj = json.loads(vcpkg_path.read_text(encoding="utf-8"))
        except ValueError as exc:
            violations.append(f"vcpkg.json invalid JSON: {exc}")
        else:
            present = [k for k in ("version-semver", "version", "version-string", "version-date") if k in vj]
            if len(present) != 1:
                violations.append(f"vcpkg.json must have exactly 1 version key, found {present}")
            else:
                key = present[0]
                vcpkg_ver = str(vj[key])
                if require_semver_key and key != "version-semver":
                    violations.append(f"vcpkg.json uses '{key}' instead of required 'version-semver'")
                if version is not None and vcpkg_ver != version:
                    violations.append(f"vcpkg.json {key} '{vcpkg_ver}' != VERSION '{version}'")

    for rel_doxy, pn in read_doxyfiles(root):
        if not pn:
            violations.append(f"{rel_doxy}: PROJECT_NUMBER is empty or missing")
        elif pn in DOXYGEN_PLACEHOLDERS:
            pass
        elif version is not None:
            valid = pn == version or (core is not None and version != core and pn == core)
            if not valid:
                violations.append(f"{rel_doxy}: PROJECT_NUMBER '{pn}' != VERSION '{version}'")

    if require_changelog:
        changelog_path = root / "CHANGELOG.md"
        if not changelog_path.is_file():
            violations.append("missing CHANGELOG.md")
        elif version is not None:
            text = changelog_path.read_text(encoding="utf-8", errors="replace")
            if not re.search(rf"^##\s+\[{re.escape(version)}\]", text, re.M):
                violations.append(f"CHANGELOG.md missing section heading '## [{version}]'")

    return {
        "root": str(root),
        "version": version,
        "core": core,
        "cmake_version": cmake_ver,
        "vcpkg_version": vcpkg_ver,
        "expected_version": expected_version,
        "passed": not violations,
        "violations": violations,
    }


def check_workspace(
    workspace: Path,
    manifest_path: Path,
    *,
    require_semver_key: bool = False,
    require_changelog: bool = False,
) -> dict:
    """Audit all C++ repositories declared in ecosystem-versions.json."""
    manifest = load_manifest(manifest_path)
    results = {}
    for repo, info in manifest["repositories"].items():
        if info.get("cpp_standard") is None or info.get("policy") == "independent":
            continue
        repo_dir = workspace / repo
        if not repo_dir.is_dir():
            results[repo] = {
                "root": str(repo_dir),
                "version": None,
                "expected_version": info.get("version"),
                "passed": False,
                "violations": [f"repository directory not found: {repo_dir}"],
            }
            continue
        results[repo] = check_repo(
            repo_dir,
            require_semver_key=require_semver_key,
            require_changelog=require_changelog,
            expected_version=info.get("version"),
        )
    return {
        "schema_version": 1,
        "train_version": manifest.get("train_version"),
        "passed": all(r["passed"] for r in results.values()),
        "results": results,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--workspace", type=Path, help="Workspace root containing ecosystem repos")
    parser.add_argument("--manifest", type=Path, help="Path to ci/ecosystem-versions.json")
    parser.add_argument("--repo", help="Repository name in manifest (for single-repo mode)")
    parser.add_argument("--require-semver-key", action="store_true", help="Require 'version-semver' in vcpkg.json")
    parser.add_argument("--require-changelog", action="store_true", help="Require '## [<VERSION>]' in CHANGELOG.md")
    parser.add_argument("--json-output", type=Path)
    args = parser.parse_args(argv)

    try:
        if args.workspace is not None:
            if args.manifest is None:
                raise ValueError("--workspace requires --manifest")
            report = check_workspace(
                args.workspace.resolve(),
                args.manifest.resolve(),
                require_semver_key=args.require_semver_key,
                require_changelog=args.require_changelog,
            )
            print(f"{'Repository':<20} {'Status':<6} {'Current':<14} {'Target':<14} Notes")
            print("-" * 80)
            for name, res in report["results"].items():
                status = "PASS" if res["passed"] else "FAIL"
                cur = res.get("version") or "-"
                tgt = res.get("expected_version") or "-"
                note = "; ".join(res["violations"]) if res["violations"] else "ok"
                print(f"{name:<20} {status:<6} {cur:<14} {tgt:<14} {note}")
            exit_code = 0 if report["passed"] else 1
        else:
            root = args.root.resolve()
            if not root.is_dir():
                raise ValueError(f"{root}: directory not found")
            expected = None
            if args.manifest is not None:
                manifest = load_manifest(args.manifest.resolve())
                repo_name = args.repo or root.name
                if repo_name not in manifest["repositories"]:
                    raise ValueError(f"repository '{repo_name}' not in manifest {args.manifest}")
                expected = manifest["repositories"][repo_name].get("version")
            report = check_repo(
                root,
                require_semver_key=args.require_semver_key,
                require_changelog=args.require_changelog,
                expected_version=expected,
            )
            if report["passed"]:
                print(f"PASS {root.name}: version={report['version']} (core={report['core']})")
                exit_code = 0
            else:
                for v in report["violations"]:
                    print(f"FAIL {root.name}: {v}")
                exit_code = 1

        if args.json_output is not None:
            args.json_output.parent.mkdir(parents=True, exist_ok=True)
            args.json_output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        return exit_code
    except (OSError, ValueError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
