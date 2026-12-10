#!/usr/bin/env python3
"""Time the pinned original/modified LLD N1 adapter on the same object.

This is the performance counterpart of tests/lld/check_n1.py.  It does not
compare NVLD with LLD and does not claim that layout time is link time: the
scope is the N1 bridge inside two builds of the same pinned LLD.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import platform
import random
import statistics
import subprocess
import tempfile
import time
from pathlib import Path

TRACE_PREFIX = "NVLD_N1 "


def run(command: list[str], env: dict[str, str] | None = None,
        timeout: int = 120) -> subprocess.CompletedProcess[str]:
    return subprocess.run([str(part) for part in command], text=True,
                          capture_output=True, env=env, timeout=timeout)


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def version(binary: Path) -> str:
    result = run([binary, "--version"])
    return (result.stdout or result.stderr).strip().splitlines()[0]


def generate_object(clang: Path, root: Path, sections: int) -> Path:
    rng = random.Random(20261210)
    lines = [".text", ".globl _start", ".type _start,@function", "_start:",
             "mov $60,%eax", "mov $42,%edi", "syscall", ".size _start,.-_start"]
    for index in range(sections):
        lines += [
            f'.section .text.n{index:05d},"ax",@progbits',
            f".p2align {rng.randrange(0, 9)}",
            f".zero {rng.randrange(0, 33)}",
        ]
    lines += [
        '.section .rodata.constant,"a",@progbits', ".p2align 13", ".zero 33",
        '.section .data.variable,"aw",@progbits', ".p2align 6", ".quad 123",
        '.section .bss.memory,"aw",@nobits', ".p2align 7", ".zero 143",
        '.section .tdata.tls,"awT",@progbits', ".p2align 5", ".long 3",
        '.section .tbss.tlszero,"awT",@nobits', ".p2align 6", ".zero 17",
        '.section .note.GNU-stack,"",@progbits',
    ]
    source = root / "many.s"
    source.write_text("\n".join(lines) + "\n")
    output = root / "many.o"
    result = run([clang, "--target=x86_64-unknown-linux-gnu", "-c", source, "-o", output])
    if result.returncode:
        raise RuntimeError(f"clang failed: {result.stderr}")
    return output


def link(tool: Path, output: Path, obj: Path, mode: str, block: int,
         threads: int, trace: bool) -> tuple[bytes, list[dict], float]:
    env = dict(os.environ)
    for name in ("NVLD_LLD_N1", "NVLD_LLD_N1_TRACE", "NVLD_LLD_N1_BLOCK", "NVLD_LLD_N1_MIN"):
        env.pop(name, None)
    env.update({
        "NVLD_LLD_N1": mode,
        "NVLD_LLD_N1_TRACE": "1" if trace else "0",
        "NVLD_LLD_N1_BLOCK": str(block),
    })
    command = [str(tool), "-static", "--build-id=none", f"--threads={threads}",
               "-o", str(output), str(obj)]
    start = time.perf_counter_ns()
    result = run(command, env=env)
    elapsed = (time.perf_counter_ns() - start) / 1e6
    if result.returncode:
        raise RuntimeError(f"lld failed ({mode}, block={block}, threads={threads}): "
                           f"{result.stdout}\n{result.stderr}")
    events = [json.loads(line[len(TRACE_PREFIX):])
              for line in result.stderr.splitlines() if line.startswith(TRACE_PREFIX)]
    return output.read_bytes(), events, elapsed


def measure(tool: Path, output: Path, obj: Path, mode: str, block: int,
            threads: int, iterations: int, warmup: int) -> dict:
    for _ in range(warmup):
        link(tool, output, obj, mode, block, threads, False)
    samples = []
    for _ in range(iterations):
        _, _, elapsed = link(tool, output, obj, mode, block, threads, False)
        samples.append(round(elapsed, 3))
    return {
        "mode": mode,
        "block": block,
        "threads": threads,
        "samples_ms": samples,
        "median_ms": round(statistics.median(samples), 3),
        "min_ms": min(samples),
        "max_ms": max(samples),
        "stdev_ms": round(statistics.stdev(samples), 3) if len(samples) > 1 else 0.0,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--clang", required=True)
    parser.add_argument("--baseline-lld", required=True)
    parser.add_argument("--modified-lld", required=True)
    parser.add_argument("--output", required=True)
    parser.add_argument("--sections", type=int, default=17000)
    parser.add_argument("--iterations", type=int, default=5)
    parser.add_argument("--warmup", type=int, default=2)
    parser.add_argument("--threads", type=int, default=4)
    args = parser.parse_args()

    clang = Path(args.clang).resolve()
    baseline = Path(args.baseline_lld).resolve()
    modified = Path(args.modified_lld).resolve()
    output = Path(args.output).resolve()
    output.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="nvld-lld-n1-") as directory:
        root = Path(directory)
        obj = generate_object(clang, root, args.sections)
        reference, _, _ = link(baseline, root / "baseline", obj, "off", 4096, 1, False)
        cases = []
        for mode, block, threads in (("off", 4096, 1), ("on", 1, 1),
                                     ("on", 7, args.threads), ("on", 4096, args.threads),
                                     ("auto", 4096, args.threads)):
            candidate, events, _ = link(modified, root / "candidate", obj, mode,
                                        block, threads, True)
            if candidate != reference:
                raise RuntimeError(f"byte mismatch: mode={mode} block={block} threads={threads}")
            timing = measure(modified, root / "timed", obj, mode, block, threads,
                             args.iterations, args.warmup)
            timing.update({
                "byte_equal": True,
                "scanned_sections": sum(int(event.get("scanned", 0)) for event in events),
                "runs": len(events),
                "applied": any(bool(event.get("applied")) for event in events),
            })
            cases.append(timing)

    report = {
        "schema": 1,
        "scope": "pinned LLD N1 adapter timing; not an NVLD-versus-LLD claim",
        "host": {"platform": platform.platform(), "machine": platform.machine()},
        "upstream-commit": "8345985565b9c9eb8bc9199eac2242dc5af1acbc",
        "tools": {
            "clang": {"path": str(clang), "version": version(clang)},
            "baseline-lld": {"path": str(baseline), "version": version(baseline),
                             "sha256": sha(baseline)},
            "modified-lld": {"path": str(modified), "version": version(modified),
                             "sha256": sha(modified)},
        },
        "workload": {"sections": args.sections},
        "object_sha256": sha(obj),
        "image_sha256": hashlib.sha256(reference).hexdigest(),
        "cases": cases,
    }
    (output / "lld-n1.json").write_text(json.dumps(report, indent=2) + "\n")
    lines = [
        "# Pinned LLD N1 adapter timing",
        "",
        f"- Host: {platform.platform()} / {platform.machine()}",
        f"- Object: {args.sections} synthetic sections",
        f"- Upstream: `{report['upstream-commit']}`",
        "- All cases are byte-equal to the baseline LLD link.",
        "",
        "| mode | block | threads | median ms | stdev | scanned | applied |",
        "|---|---:|---:|---:|---:|---:|---|",
    ]
    for case in cases:
        lines.append(
            f"| {case['mode']} | {case['block']} | {case['threads']} | "
            f"{case['median_ms']} | {case['stdev_ms']} | {case['scanned_sections']} | "
            f"{'yes' if case['applied'] else 'no'} |"
        )
    lines += [
        "",
        "This measures the LLD adapter path, not NVLD.  Do not compare these",
        "numbers with NVLD link times or use them as a whole-link speedup.",
        "",
    ]
    (output / "lld-n1.md").write_text("\n".join(lines))
    print("\n".join(lines))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
