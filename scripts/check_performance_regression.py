#!/usr/bin/env python3
"""
Detect performance regressions from Google Benchmark JSON outputs and generate a markdown report.
"""

import argparse
import json
import sys
from typing import Any, Dict, List, Optional, Tuple


def load_json(file_path: str) -> dict:
    """Load a Google Benchmark JSON file."""
    try:
        with open(file_path, 'r', encoding='utf-8') as f:
            return json.load(f)
    except FileNotFoundError:
        return {}


def _canonical_name(bench: Dict[str, Any]) -> str:
    """Return the benchmark name stripped of aggregate suffixes (_median/_mean)."""
    run_name = bench.get('run_name')
    if run_name:
        return str(run_name)
    name = str(bench.get('name', ''))
    agg = bench.get('aggregate_name')
    if agg and name.endswith(f'_{agg}'):
        return name[: -len(agg) - 1]
    for suffix in ('_median', '_mean'):
        if name.endswith(suffix):
            return name[: -len(suffix)]
    return name


def extract_benchmarks(data: Dict[str, Any]) -> Dict[str, Dict[str, Any]]:
    """Index benchmark entries by canonical name, preferring median over mean and skipping stddev/cv."""
    priority_map = {'median': 3, 'mean': 2, None: 1}
    selected: Dict[str, Tuple[int, Dict[str, Any]]] = {}

    for bench in data.get('benchmarks', []):
        agg = bench.get('aggregate_name')
        if agg in ('stddev', 'cv'):
            continue
        prio = priority_map.get(agg, 0)
        if prio == 0:
            continue
        cname = _canonical_name(bench)
        if not cname:
            continue
        prev = selected.get(cname)
        if prev is None or prio > prev[0]:
            selected[cname] = (prio, bench)

    return {name: entry for name, (_, entry) in selected.items()}


def _cache_signature(ctx: Dict[str, Any]) -> Tuple[Tuple[Any, Any, Any], ...]:
    caches = ctx.get('caches') or []
    return tuple(
        (c.get('type'), c.get('level'), c.get('size'))
        for c in sorted(
            caches,
            key=lambda item: (str(item.get('type', '')), int(item.get('level', 0)), int(item.get('size', 0))),
        )
    )


def contexts_compatible(current_ctx: Optional[Dict[str, Any]], baseline_ctx: Optional[Dict[str, Any]]) -> Tuple[bool, str]:
    """Check whether two benchmark hardware contexts are comparable."""
    if not current_ctx or not baseline_ctx:
        return True, ''

    curr_cpus = current_ctx.get('num_cpus')
    base_cpus = baseline_ctx.get('num_cpus')
    if curr_cpus is not None and base_cpus is not None and curr_cpus != base_cpus:
        return False, f'CPU count differs ({curr_cpus} vs {base_cpus})'

    curr_caches = _cache_signature(current_ctx)
    base_caches = _cache_signature(baseline_ctx)
    if curr_caches and base_caches and curr_caches != base_caches:
        return False, 'CPU cache topology differs between runners'

    return True, ''


def check_regression(current: dict, baseline: dict, threshold: float) -> tuple:
    """Compare current and baseline benchmarks and return (regressions, improvements)."""
    regressions = []
    improvements = []

    current_benchmarks = extract_benchmarks(current)
    baseline_benchmarks = extract_benchmarks(baseline)

    for name, curr_bench in current_benchmarks.items():
        if name not in baseline_benchmarks:
            continue

        base_bench = baseline_benchmarks[name]

        curr_time = curr_bench.get('real_time', curr_bench.get('cpu_time', 0))
        base_time = base_bench.get('real_time', base_bench.get('cpu_time', 0))

        if base_time == 0:
            continue

        change_pct = ((curr_time - base_time) / base_time) * 100.0

        if change_pct > threshold:
            regressions.append({
                'name': name,
                'current': curr_time,
                'baseline': base_time,
                'change_pct': change_pct,
            })
        elif change_pct < -threshold:
            improvements.append({
                'name': name,
                'current': curr_time,
                'baseline': base_time,
                'change_pct': change_pct,
            })

    return regressions, improvements


def generate_regression_report(
    regressions: list,
    improvements: list,
    threshold: float,
    hardware_mismatch_reason: str = '',
    informational_only: bool = False,
) -> str:
    """Render regression comparison results as markdown."""
    report: List[str] = []

    if informational_only and hardware_mismatch_reason:
        report.append("## Informational Comparison (Different Runner Hardware)\n\n")
        report.append(
            f"> Runner hardware differs from baseline ({hardware_mismatch_reason}). "
            "Same-runner interleaved A/B in **Performance Regression** is the authoritative "
            "regression gate; standalone cross-hardware deltas below are informational only.\n\n"
        )
        all_changes = sorted(
            regressions + improvements,
            key=lambda x: x['change_pct'],
            reverse=True,
        )
        if all_changes:
            report.append(f"| Benchmark | Current | Baseline | Delta (>{threshold}% threshold) |\n")
            report.append("|-----------|---------|----------|-------------------------------|\n")
            for item in all_changes:
                report.append(
                    f"| {item['name']} | {item['current']:.2f} ns | "
                    f"{item['baseline']:.2f} ns | {item['change_pct']:+.2f}% |\n"
                )
            report.append("\n")
        else:
            report.append("No deltas exceeding threshold detected.\n\n")
        return ''.join(report)

    if regressions:
        report.append(f"## ⚠️ Performance Regressions (>{threshold}% slower)\n\n")
        report.append("| Benchmark | Current | Baseline | Change |\n")
        report.append("|-----------|---------|----------|--------|\n")

        for reg in sorted(regressions, key=lambda x: x['change_pct'], reverse=True):
            report.append(
                f"| {reg['name']} | {reg['current']:.2f} ns | "
                f"{reg['baseline']:.2f} ns | "
                f"🔴 +{reg['change_pct']:.2f}% |\n"
            )

        report.append("\n")

    if improvements:
        report.append(f"## ✅ Performance Improvements (>{threshold}% faster)\n\n")
        report.append("| Benchmark | Current | Baseline | Change |\n")
        report.append("|-----------|---------|----------|--------|\n")

        for imp in sorted(improvements, key=lambda x: x['change_pct']):
            report.append(
                f"| {imp['name']} | {imp['current']:.2f} ns | "
                f"{imp['baseline']:.2f} ns | "
                f"🟢 {imp['change_pct']:.2f}% |\n"
            )

        report.append("\n")

    if not regressions and not improvements:
        report.append("## ✅ No significant performance changes detected\n\n")

    return ''.join(report)


def main():
    parser = argparse.ArgumentParser(description='Check for performance regressions')
    parser.add_argument('--current', required=True, help='Current benchmark JSON')
    parser.add_argument('--baseline', required=True, help='Baseline benchmark JSON')
    parser.add_argument(
        '--threshold',
        type=float,
        default=5.0,
        help='Regression threshold percentage (default: 5.0)',
    )
    parser.add_argument('--output', required=True, help='Output markdown file')
    parser.add_argument(
        '--strict-hardware',
        action='store_true',
        help='Fail on regressions even when runner hardware differs from baseline',
    )

    args = parser.parse_args()

    current = load_json(args.current)
    baseline = load_json(args.baseline)

    hw_ok, hw_reason = contexts_compatible(current.get('context'), baseline.get('context'))
    informational_only = (not hw_ok) and (not args.strict_hardware)

    regressions, improvements = check_regression(current, baseline, args.threshold)
    report = generate_regression_report(
        regressions,
        improvements,
        args.threshold,
        hardware_mismatch_reason=hw_reason,
        informational_only=informational_only,
    )

    with open(args.output, 'w', encoding='utf-8') as f:
        f.write(report)

    if informational_only:
        print(f"Informational comparison only ({hw_reason}); skipping regression failure.")
        sys.exit(0)

    if regressions:
        print(f"⚠️ {len(regressions)} performance regression(s) detected!")
        sys.exit(1)
    else:
        print("✅ No performance regressions detected")
        sys.exit(0)


if __name__ == '__main__':
    main()
