#!/usr/bin/env python3
"""Collect the NVLD size baseline: binaries, generated ELF, cache and map.

The script records bytes and structural fields; it does not decide whether a
size is good.  Run it with the same build options and inputs that produced the
performance artifacts, and keep the JSON next to the timing data.
"""

from __future__ import annotations

import argparse
import gzip
import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

BINARIES = (
    "nvld",
    "nvld-profile-import",
    "nvld-sdk-inspect",
    "nvld-sdk-bind",
    "nvld-object-bind",
    "nvld-compiler-link",
)


def run(command: list[str]) -> subprocess.CompletedProcess[str]:
    try:
        return subprocess.run([str(part) for part in command], text=True, capture_output=True)
    except FileNotFoundError:
        return subprocess.CompletedProcess(command, 127, "", "tool not found")


def first_line(text: str) -> str:
    lines = [line.strip() for line in text.splitlines() if line.strip()]
    return lines[0] if lines else ""


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def gzip_size(path: Path) -> int:
    with tempfile.NamedTemporaryFile(suffix=".gz", delete=False) as handle:
        name = Path(handle.name)
    try:
        with path.open("rb") as source, gzip.open(name, "wb", compresslevel=9) as destination:
            shutil.copyfileobj(source, destination)
        return name.stat().st_size
    finally:
        name.unlink(missing_ok=True)


def size_fields(path: Path) -> dict:
    for tool in ("size", "llvm-size"):
        if not shutil.which(tool):
            continue
        result = run([tool, str(path)])
        if result.returncode:
            continue
        lines = [line for line in result.stdout.splitlines() if line.strip()]
        if len(lines) < 2:
            continue
        fields = lines[-1].split()
        if len(fields) < 4:
            continue
        try:
            return {"text": int(fields[0]), "data": int(fields[1]), "bss": int(fields[2])}
        except ValueError:
            continue
    return {}


def elf_load_segments(path: Path) -> list[dict]:
    result = None
    for tool in ("readelf", "llvm-readelf"):
        if not shutil.which(tool):
            continue
        candidate = run([tool, "-lW", str(path)])
        if candidate.returncode == 0:
            result = candidate
            break
    if not result:
        return []
    segments = []
    for line in result.stdout.splitlines():
        match = re.match(r"\s*LOAD\s+(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s+"
                         r"(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s+"
                         r"([RWE ]+)\s+(0x[0-9a-fA-F]+)", line)
        if not match:
            continue
        segments.append({
            "offset": int(match.group(1), 16),
            "vaddr": int(match.group(2), 16),
            "filesz": int(match.group(3), 16),
            "memsz": int(match.group(4), 16),
            "flags": match.group(5).strip(),
            "align": int(match.group(6), 16),
        })
    return segments


def stripped_size(path: Path) -> int | None:
    with tempfile.TemporaryDirectory() as directory:
        copy = Path(directory) / path.name
        shutil.copy2(path, copy)
        stripped = shutil.which("llvm-strip") or shutil.which("strip")
        if not stripped:
            return None
        result = run([stripped, "--strip-all", str(copy)])
        if result.returncode:
            return None
        return copy.stat().st_size


def artifact_info(path: Path) -> dict:
    info = {
        "path": str(path),
        "bytes": path.stat().st_size,
        "sha256": sha256(path),
        "file": first_line(run(["file", str(path)]).stdout),
        "size": size_fields(path),
        "load_segments": elf_load_segments(path),
        "gzip_bytes": gzip_size(path),
    }
    stripped = stripped_size(path)
    if stripped is not None:
        info["stripped_bytes"] = stripped
    return info


def dynamic_dependencies(path: Path) -> list[str]:
    if shutil.which("ldd"):
        result = run(["ldd", str(path)])
        if result.returncode == 0:
            return [line.strip() for line in result.stdout.splitlines() if line.strip()]
    if shutil.which("otool"):
        result = run(["otool", "-L", str(path)])
        if result.returncode == 0:
            return [line.strip() for line in result.stdout.splitlines()[1:] if line.strip()]
    return []


def binary_info(path: Path, debug_copy: bool) -> dict:
    info = {
        "path": str(path),
        "bytes": path.stat().st_size,
        "sha256": sha256(path),
        "file": first_line(run(["file", str(path)]).stdout),
        "size": size_fields(path),
        "dependencies": dynamic_dependencies(path),
        "gzip_bytes": gzip_size(path),
    }
    if debug_copy:
        stripped = stripped_size(path)
        if stripped is not None:
            info["stripped_bytes"] = stripped
    return info


def cache_info(directory: Path) -> dict:
    files = []
    total = 0
    for path in sorted(directory.rglob("*")):
        if not path.is_file():
            continue
        size = path.stat().st_size
        total += size
        files.append({"path": path.relative_to(directory).as_posix(), "bytes": size})
    return {
        "path": str(directory),
        "bytes": total,
        "files": files,
        "certificate_bytes": next((item["bytes"] for item in files
                                   if item["path"] == "current.cert"), None),
        "fast_bytes": next((item["bytes"] for item in files
                            if item["path"] == "current.fast"), None),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--nvld-bin-dir", required=True)
    parser.add_argument("--output", required=True)
    parser.add_argument("--artifact", action="append", default=[])
    parser.add_argument("--cache-dir", action="append", default=[])
    parser.add_argument("--map", action="append", default=[])
    parser.add_argument("--no-debug-copy", action="store_true")
    args = parser.parse_args()

    bin_dir = Path(args.nvld_bin_dir).resolve()
    output = Path(args.output).resolve()
    output.mkdir(parents=True, exist_ok=True)

    report = {
        "schema": 1,
        "scope": "NVLD size baseline; bytes only, not a performance conclusion",
        "host": {"platform": platform.platform(), "machine": platform.machine()},
        "binaries": [],
        "artifacts": [],
        "caches": [],
        "maps": [],
    }
    for name in BINARIES:
        path = bin_dir / name
        if path.is_file():
            report["binaries"].append(binary_info(path, not args.no_debug_copy))
    for item in args.artifact:
        path = Path(item).resolve()
        if path.is_file():
            report["artifacts"].append(artifact_info(path))
    for item in args.cache_dir:
        path = Path(item).resolve()
        if path.is_dir():
            report["caches"].append(cache_info(path))
    for item in args.map:
        path = Path(item).resolve()
        if path.is_file():
            report["maps"].append({"path": str(path), "bytes": path.stat().st_size})

    (output / "size.json").write_text(json.dumps(report, indent=2) + "\n")

    lines = [
        "# NVLD size baseline",
        "",
        f"- Host: {platform.platform()} / {platform.machine()}",
        "- Bytes only; see `size.json` for hashes, segments and dependencies.",
        "",
        "## Binaries",
        "",
        "| binary | bytes | gzip | stripped | notes |",
        "|---|---:|---:|---:|---|",
    ]
    for item in report["binaries"]:
        lines.append(
            f"| {Path(item['path']).name} | {item['bytes']} | {item['gzip_bytes']} | "
            f"{item.get('stripped_bytes', '')} | {item['file']} |"
        )
    if report["artifacts"]:
        lines += ["", "## Generated ELF", "",
                  "| artifact | bytes | gzip | text | data | bss | LOAD filesz |",
                  "|---|---:|---:|---:|---:|---:|---:|"]
        for item in report["artifacts"]:
            load = sum(segment["filesz"] for segment in item["load_segments"])
            size = item["size"]
            lines.append(
                f"| {Path(item['path']).name} | {item['bytes']} | {item['gzip_bytes']} | "
                f"{size.get('text', '')} | {size.get('data', '')} | {size.get('bss', '')} | {load} |"
            )
    if report["caches"]:
        lines += ["", "## Cache", "",
                  "| cache | total bytes | current.cert | current.fast |",
                  "|---|---:|---:|---:|"]
        for item in report["caches"]:
            lines.append(
                f"| {Path(item['path']).name} | {item['bytes']} | "
                f"{item['certificate_bytes'] or ''} | {item['fast_bytes'] or ''} |"
            )
    if report["maps"]:
        lines += ["", "## Link maps", "", "| map | bytes |", "|---|---:|"]
        for item in report["maps"]:
            lines.append(f"| {Path(item['path']).name} | {item['bytes']} |")
    lines.append("")
    (output / "size-summary.md").write_text("\n".join(lines))
    print("\n".join(lines))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
