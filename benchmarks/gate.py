#!/usr/bin/env python3
"""Validate a benchmark result and optionally enforce a regression budget.

The gate always checks structural correctness and byte equality.  When a
baseline result is supplied, it also fails on a per-run median regression
larger than --max-regression.  It deliberately ignores LLD reference rows:
they are not a fair NVLD baseline.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path


def load(path: Path) -> dict:
    if path.is_dir():
        path = path / "link-results.json"
    return json.loads(path.read_text())


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--results", required=True,
                        help="result directory or link-results.json")
    parser.add_argument("--baseline", help="previous link-results.json")
    parser.add_argument("--max-regression", type=float, default=0.15,
                        help="allowed median regression as a fraction (default 0.15)")
    parser.add_argument("--output", help="write gate.json and gate.md here")
    args = parser.parse_args()

    current = load(Path(args.results))
    problems: list[str] = []
    if current.get("schema") != 1:
        problems.append("unexpected result schema")
    runs = current.get("runs")
    if not isinstance(runs, list) or not runs:
        problems.append("no runs found")
        runs = []
    for run in runs:
        name = run.get("name", "<unnamed>")
        if not run.get("samples_ms"):
            problems.append(f"{name}: no samples")
        if not isinstance(run.get("median_ms"), (int, float)) or run.get("median_ms", 0) <= 0:
            problems.append(f"{name}: invalid median")
        if run.get("name", "").startswith("lld_"):
            continue
        if not run.get("byte_equal_baseline") and "n3" not in name:
            problems.append(f"{name}: output is not byte-equal to baseline")
    verification = current.get("verification", {})
    if verification.get("n1_n2_byte_equal") is False:
        problems.append("N1/N2 byte-equality flag is false")

    comparisons = []
    baseline_path = Path(args.baseline) if args.baseline else None
    if baseline_path:
        baseline = load(baseline_path)
        previous = {run.get("name"): run for run in baseline.get("runs", [])}
        for run in runs:
            name = run.get("name", "")
            if name.startswith("lld_") or name not in previous:
                continue
            old = previous[name].get("median_ms")
            new = run.get("median_ms")
            if not isinstance(old, (int, float)) or old <= 0 or not isinstance(new, (int, float)):
                continue
            ratio = new / old
            comparisons.append({"name": name, "baseline_ms": old, "current_ms": new,
                                "ratio": round(ratio, 4)})
            if ratio > 1.0 + args.max_regression:
                problems.append(f"{name}: median regression {ratio:.2f}x exceeds "
                                f"{1.0 + args.max_regression:.2f}x")

    report = {
        "schema": 1,
        "ok": not problems,
        "max_regression": args.max_regression,
        "problems": problems,
        "comparisons": comparisons,
        "source": str(Path(args.results)),
        "baseline": str(baseline_path) if baseline_path else None,
    }
    if args.output:
        output = Path(args.output)
        output.mkdir(parents=True, exist_ok=True)
        (output / "gate.json").write_text(json.dumps(report, indent=2) + "\n")
        lines = ["# Benchmark gate", "", f"- Result: `{report['ok']}`",
                 f"- Source: `{report['source']}`"]
        if problems:
            lines += ["", "## Problems", ""] + [f"- {item}" for item in problems]
        if comparisons:
            lines += ["", "## Median comparison", "",
                      "| run | baseline ms | current ms | ratio |",
                      "|---|---:|---:|---:|"]
            for item in comparisons:
                lines.append(f"| {item['name']} | {item['baseline_ms']} | "
                             f"{item['current_ms']} | {item['ratio']}x |")
        lines.append("")
        (output / "gate.md").write_text("\n".join(lines))
    print(json.dumps(report, indent=2))
    return 0 if report["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
