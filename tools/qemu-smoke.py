#!/usr/bin/env python3
"""Run a static Linux x86-64 ELF under QEMU on a non-Linux host.

This builds a tiny initramfs from a kernel, a static busybox and the target
program.  It is a cross-host execution check, not a benchmark: use it on
macOS to verify that NVLD output actually runs on Linux, and use a real
Linux host for timing.
"""

from __future__ import annotations

import argparse
import gzip
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

MARKER = "QEMU-LINUX: exit="


def run(command: list[str], cwd: Path | None = None) -> subprocess.CompletedProcess[str]:
    return subprocess.run([str(part) for part in command], cwd=cwd,
                          text=True, capture_output=True)


def build_initramfs(root: Path, busybox: Path, program: Path, expected: int) -> Path:
    bin_dir = root / "bin"
    bin_dir.mkdir(parents=True)
    shutil.copy2(busybox, bin_dir / "busybox")
    (bin_dir / "busybox").chmod(0o755)
    for name in ("sh", "mount", "umount", "poweroff", "reboot",
                 "echo", "cat", "ls", "sleep"):
        (bin_dir / name).symlink_to("busybox")
    for name in ("proc", "sys", "dev", "tmp"):
        (root / name).mkdir()
    shutil.copy2(program, root / "program")
    (root / "program").chmod(0o755)
    init = root / "init"
    init.write_text(
        "#!/bin/sh\n"
        "export PATH=/bin\n"
        "mount -t proc proc /proc 2>/dev/null\n"
        "mount -t sysfs sysfs /sys 2>/dev/null\n"
        "echo 'QEMU-LINUX: starting'\n"
        "/program\n"
        f"code=$?\n"
        f"echo '{MARKER}'$code\n"
        "poweroff -f\n"
    )
    init.chmod(0o755)
    archive = root.parent / "initramfs.cpio.gz"
    listing = subprocess.run(
        ["find", ".", "-print"], cwd=root, text=True, capture_output=True, check=True
    ).stdout
    cpio = subprocess.run(
        ["cpio", "-o", "-H", "newc"], cwd=root, input=listing,
        text=True, capture_output=True, check=True
    )
    with gzip.open(archive, "wb", compresslevel=9) as output:
        output.write(cpio.stdout.encode())
    return archive


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-x86_64")
    parser.add_argument("--kernel", required=True)
    parser.add_argument("--busybox", required=True)
    parser.add_argument("--program", required=True)
    parser.add_argument("--expected-exit", type=int, default=42)
    parser.add_argument("--timeout", type=int, default=120)
    parser.add_argument("--memory", default="512M")
    parser.add_argument("--smp", type=int, default=2)
    parser.add_argument("--output", help="write a JSON summary here")
    parser.add_argument("--keep", help="keep the generated initramfs in this directory")
    args = parser.parse_args()

    qemu = shutil.which(args.qemu)
    if not qemu:
        print(f"error: {args.qemu} not found", file=sys.stderr)
        return 2
    kernel = Path(args.kernel).resolve()
    busybox = Path(args.busybox).resolve()
    program = Path(args.program).resolve()
    for path in (kernel, busybox, program):
        if not path.is_file():
            print(f"error: missing {path}", file=sys.stderr)
            return 2

    with tempfile.TemporaryDirectory(prefix="nvld-qemu-") as directory:
        root = Path(directory) / "root"
        root.mkdir()
        initramfs = build_initramfs(root, busybox, program, args.expected_exit)
        command = [
            qemu, "-machine", "q35", "-m", args.memory, "-smp", str(args.smp),
            "-kernel", str(kernel), "-initrd", str(initramfs),
            "-append", "console=ttyS0 panic=-1", "-nographic", "-no-reboot",
        ]
        started = time.monotonic()
        process = subprocess.Popen(command, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, text=True)
        try:
            output, _ = process.communicate(timeout=args.timeout)
        except subprocess.TimeoutExpired:
            process.kill()
            output, _ = process.communicate()
            print("error: QEMU timed out", file=sys.stderr)
            print(output[-4000:], file=sys.stderr)
            return 3
        elapsed = round(time.monotonic() - started, 3)
        marker = f"{MARKER}{args.expected_exit}"
        ok = marker in output
        summary = {
            "schema": 1,
            "qemu": qemu,
            "kernel": str(kernel),
            "busybox": str(busybox),
            "program": str(program),
            "expected_exit": args.expected_exit,
            "observed_marker": next((line for line in output.splitlines()
                                     if line.startswith(MARKER)), None),
            "ok": ok,
            "elapsed_s": elapsed,
            "qemu_returncode": process.returncode,
        }
        if args.keep:
            keep = Path(args.keep).resolve()
            keep.mkdir(parents=True, exist_ok=True)
            shutil.copy2(initramfs, keep / "initramfs.cpio.gz")
            (keep / "qemu-smoke.json").write_text(json.dumps(summary, indent=2) + "\n")
            (keep / "qemu.log").write_text(output)
        if args.output:
            Path(args.output).write_text(json.dumps(summary, indent=2) + "\n")
        print(json.dumps(summary, indent=2))
        if not ok:
            print(output[-4000:], file=sys.stderr)
        return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
