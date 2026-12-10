#!/usr/bin/env python3
"""Run NVLD benchmark scenarios and collect reproducible metadata.

This is the repository entry point.  It does not contain performance claims;
it runs the fixture generators, writes raw JSON and a Markdown summary, and
records the host/tool/source identity needed to interpret the numbers.
"""

from __future__ import annotations

import argparse
import datetime
import json
import os
import platform
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def run(command: list[str], cwd: Path | None = None) -> subprocess.CompletedProcess[str]:
    return subprocess.run([str(part) for part in command], cwd=cwd, text=True,
                          capture_output=True)


def git(*args: str) -> str:
    result = run(["git", *args], cwd=ROOT)
    return result.stdout.strip() if result.returncode == 0 else ""


def find_tool(name: str, hints: list[str]) -> str | None:
    found = shutil.which(name)
    if found:
        return found
    for hint in hints:
        candidate = Path(hint) / name
        if candidate.is_file() and os.access(candidate, os.X_OK):
            return str(candidate)
    return None


def default_build_dir() -> Path:
    for name in ("release", "debug"):
        candidate = ROOT / "build" / name
        if (candidate / "nvld").is_file():
            return candidate
    return ROOT / "build" / "release"


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", nargs="?", default="quick",
                        choices=("quick", "all", "link", "n1", "size"))
    parser.add_argument("--build-dir", default=str(default_build_dir()))
    parser.add_argument("--output", help="result directory (default: results/<timestamp>)")
    parser.add_argument("--sections", type=int)
    parser.add_argument("--members", type=int)
    parser.add_argument("--iterations", type=int)
    parser.add_argument("--threads", type=int, default=min(4, os.cpu_count() or 1))
    parser.add_argument("--n1-items", type=int, default=10_000_000)
    parser.add_argument("--n1-threads", type=int, default=16)
    parser.add_argument("--clang")
    parser.add_argument("--llvm-ar")
    parser.add_argument("--lld")
    parser.add_argument("--no-lld", action="store_true")
    parser.add_argument("--no-n2", action="store_true")
    parser.add_argument("--no-execute", action="store_true")
    parser.add_argument("--artifact", action="append", default=[],
                        help="ELF artifact to include in the size baseline")
    parser.add_argument("--cache-dir", action="append", default=[],
                        help="N2 cache directory to include in the size baseline")
    parser.add_argument("--map", action="append", default=[],
                        help="link map to include in the size baseline")
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    build = Path(args.build_dir).resolve()
    nvld = build / "nvld"
    if not nvld.is_file():
        print(f"error: missing {nvld}; build first with cmake --preset clang-release",
              file=sys.stderr)
        return 2
    needs_link_tools = args.mode in {"quick", "all", "link"}
    clang = args.clang or find_tool("clang", ["/usr/lib/llvm-18/bin",
                                              "/opt/homebrew/opt/llvm@18/bin"])
    llvm_ar = args.llvm_ar or find_tool("llvm-ar", ["/usr/lib/llvm-18/bin",
                                                    "/opt/homebrew/opt/llvm@18/bin"])
    lld = args.lld or find_tool("ld.lld", ["/usr/lib/llvm-18/bin",
                                          "/opt/homebrew/opt/llvm@18/bin"])
    if needs_link_tools and (not clang or not llvm_ar):
        print("error: clang and llvm-ar are required", file=sys.stderr)
        return 2
    if needs_link_tools and not lld and not args.no_lld:
        print("warning: ld.lld not found; disabling the LLD reference", file=sys.stderr)
        args.no_lld = True

    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%d-%H%M%S")
    output = Path(args.output or ROOT / "results" / stamp).resolve()
    output.mkdir(parents=True, exist_ok=True)

    metadata = {
        "schema": 1,
        "mode": args.mode,
        "created": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "host": {
            "platform": platform.platform(),
            "machine": platform.machine(),
            "cpu_count": os.cpu_count(),
        },
        "source": {
            "commit": git("rev-parse", "HEAD"),
            "dirty": bool(git("status", "--porcelain")),
            "status": git("status", "--short"),
        },
        "tools": {
            "nvld": str(nvld),
            "clang": clang,
            "llvm-ar": llvm_ar,
            "ld.lld": lld,
        },
    }
    (output / "metadata.json").write_text(json.dumps(metadata, indent=2) + "\n")

    if args.mode in {"quick", "all", "link"}:
        sections = args.sections or (2000 if args.mode == "quick" else 20000)
        members = args.members or (100 if args.mode == "quick" else 200)
        iterations = args.iterations or (2 if args.mode == "quick" else 5)
        command = [
            sys.executable, str(ROOT / "benchmarks" / "link.py"),
            "--nvld-bin", str(build),
            "--clang", clang,
            "--llvm-ar", llvm_ar,
            "--output", str(output / "link"),
            "--sections", str(sections),
            "--members", str(members),
            "--iterations", str(iterations),
            "--threads", str(args.threads),
        ]
        if lld and not args.no_lld:
            command += ["--lld", lld]
        else:
            command += ["--no-lld"]
        if args.no_n2:
            command += ["--no-n2"]
        if args.no_execute:
            command += ["--no-execute"]
        if args.mode == "all":
            command += ["--with-n3"]
        print("[run] " + " ".join(command), flush=True)
        result = run(command)
        sys.stdout.write(result.stdout)
        sys.stderr.write(result.stderr)
        if result.returncode:
            print(f"error: link benchmark failed ({result.returncode})", file=sys.stderr)
            return result.returncode
        if (output / "link" / "link-results.json").is_file():
            shutil.copy2(output / "link" / "link-results.json", output / "link-results.json")
        if (output / "link" / "link-summary.md").is_file():
            shutil.copy2(output / "link" / "link-summary.md", output / "link-summary.md")

    if args.mode in {"quick", "all", "n1"}:
        n1 = build / "nvld-n1-bench"
        if not n1.is_file():
            print(f"error: missing {n1}; configure with -DNVLD_BUILD_BENCHMARKS=ON",
                  file=sys.stderr)
            return 2
        command = [str(n1), str(args.n1_items), "3" if args.mode == "quick" else "5",
                   str(args.n1_threads)]
        print("[run] " + " ".join(command), flush=True)
        result = run(command)
        if result.returncode:
            print(result.stderr, file=sys.stderr)
            return result.returncode
        (output / "n1.json").write_text(result.stdout)
        print(result.stdout, flush=True)

    if args.mode in {"quick", "all", "size"}:
        command = [
            sys.executable, str(ROOT / "benchmarks" / "size.py"),
            "--nvld-bin-dir", str(build),
            "--output", str(output / "size"),
        ]
        for artifact in args.artifact:
            command += ["--artifact", artifact]
        for cache in args.cache_dir:
            command += ["--cache-dir", cache]
        for map_path in args.map:
            command += ["--map", map_path]
        print("[run] " + " ".join(command), flush=True)
        result = run(command)
        sys.stdout.write(result.stdout)
        sys.stderr.write(result.stderr)
        if result.returncode:
            print(f"error: size baseline failed ({result.returncode})", file=sys.stderr)
            return result.returncode

    summary = [
        "# NVLD benchmark run",
        "",
        f"- Mode: `{args.mode}`",
        f"- Host: {platform.platform()} / {platform.machine()}",
        f"- Source: `{metadata['source']['commit'] or 'unknown'}`"
        + (" (dirty)" if metadata["source"]["dirty"] else ""),
        f"- NVLD: `{nvld}`",
        f"- Output: `{output}`",
        "",
        "See `link-summary.md`, `n1.json`, and `size/size-summary.md` for the",
        "measured values.  This summary only records identity and scope.",
        "",
    ]
    (output / "SUMMARY.md").write_text("\n".join(summary))
    print(f"[run] wrote {output / 'SUMMARY.md'}", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
