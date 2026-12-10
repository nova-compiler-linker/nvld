#!/usr/bin/env python3
"""NVLD link benchmark: end-to-end CLI, N1 on/off, N2 cold/hit, LLD reference.

Designed to run from the one-click bundle on a Linux x86-64 machine.  The
fixture is generated locally with clang; no network or Nova compiler needed.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import platform
import random
import re
import shutil
import statistics
import subprocess
import sys
import time
from pathlib import Path

TARGET = {
    "profile": "x86_64-linux-gnu",
    "os": "linux",
    "arch": "x86_64",
    "environment": "gnu",
    "cpu-features": [],
    "minimum-os": "4.19",
    "minimum-libc": "2.36",
    "abi": "nvc-nova-2.0-elf-v1",
    "runtime": {"family": "nova-runtime-v1", "minimum-version": "1.0.0"},
}


def sha(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def run(cmd, cwd=None, timeout=600, env=None):
    result = subprocess.run(
        [str(c) for c in cmd],
        cwd=cwd,
        text=True,
        capture_output=True,
        timeout=timeout,
        env=env,
    )
    return result


def must(cmd, cwd=None, timeout=600, env=None):
    result = run(cmd, cwd=cwd, timeout=timeout, env=env)
    if result.returncode != 0:
        raise RuntimeError(
            f"command failed ({result.returncode}): {' '.join(map(str, cmd))}\n"
            f"stdout:\n{result.stdout[-4000:]}\nstderr:\n{result.stderr[-4000:]}"
        )
    return result


def assemble(clang: Path, root: Path, name: str, text: str) -> Path:
    src = root / f"{name}.s"
    out = root / f"{name}.o"
    src.write_text(text)
    must([clang, "--target=x86_64-unknown-linux-gnu", "-c", src, "-o", out])
    return out


def bind(bind_tool: Path, raw: Path, record: Path, out: Path) -> Path:
    payload = out.with_suffix(".abi.json")
    data = record.read_bytes()
    if len(data) <= 48:
        raise RuntimeError(f"bad ABI record: {record}")
    payload.write_bytes(data[48:])
    must([bind_tool, raw, payload, out])
    return out


def generate_fixture(root: Path, clang: Path, ar: Path, nvld_bin: Path, sections: int, members: int):
    must([nvld_bin / "nvld-session-tests", "emit", root])

    crt = assemble(
        clang,
        root,
        "crt",
        ".text\n.globl _start\n.type _start,@function\n"
        "_start: call main; mov %eax,%edi; mov $60,%eax; syscall\n"
        ".size _start,.-_start\n.section .note.GNU-stack,\"\",@progbits\n",
    )
    app = assemble(
        clang,
        root,
        "app",
        ".section .text.main,\"ax\",@progbits\n"
        ".globl main,_NV4demo3app4main_vE\n"
        ".type main,@function\n.type _NV4demo3app4main_vE,@function\n"
        "main: jmp _NV4demo3app4main_vE\n"
        "_NV4demo3app4main_vE: call _NV4demo3lib4help_vE; add hotword(%rip),%eax; ret\n"
        ".section .rodata.hotword,\"a\",@progbits\n.globl hotword\nhotword: .long 0\n"
        ".section .note.GNU-stack,\"\",@progbits\n",
    )
    lib = assemble(
        clang,
        root,
        "lib",
        ".text\n.globl _NV4demo3lib4help_vE\n"
        ".type _NV4demo3lib4help_vE,@function\n"
        "_NV4demo3lib4help_vE: jmp native_host\n"
        ".section .note.GNU-stack,\"\",@progbits\n",
    )
    host = assemble(
        clang,
        root,
        "host",
        ".text\n.globl native_host\n.type native_host,@function\n"
        "native_host: mov $42,%eax; ret\n"
        ".section .note.GNU-stack,\"\",@progbits\n",
    )
    must([ar, "rcs", root / "native.a", host])

    app_bound = bind(nvld_bin / "nvld-object-bind", app, root / "app.abi", root / "app.bound.o")
    lib_bound = bind(nvld_bin / "nvld-object-bind", lib, root / "lib.abi", root / "lib.bound.o")

    # A large layout workload: thousands of small input sections in .text/.rodata/.data/.bss.
    rng = random.Random(20261210)
    lines = []
    for i in range(sections):
        kind = i % 4
        if kind == 0:
            lines += [
                f'.section .text.b{i:05d},"ax",@progbits',
                f".p2align {rng.randrange(0, 9)}",
                f".globl big_{i:05d}",
                f".type big_{i:05d},@function",
                f"big_{i:05d}:",
                f".zero {rng.randrange(0, 33)}",
                f".size big_{i:05d},.-big_{i:05d}",
            ]
        elif kind == 1:
            lines += [
                f'.section .rodata.b{i:05d},"a",@progbits',
                f".p2align {rng.randrange(0, 7)}",
                f".globl robig_{i:05d}",
                f"robig_{i:05d}:",
                f".zero {rng.randrange(0, 65)}",
            ]
        elif kind == 2:
            lines += [
                f'.section .data.b{i:05d},"aw",@progbits',
                f".p2align {rng.randrange(0, 6)}",
                f".globl dbig_{i:05d}",
                f"dbig_{i:05d}:",
                f".quad {i}",
            ]
        else:
            lines += [
                f'.section .bss.b{i:05d},"aw",@nobits',
                f".p2align {rng.randrange(0, 6)}",
                f".globl bbig_{i:05d}",
                f"bbig_{i:05d}:",
                f".zero {rng.randrange(0, 129)}",
            ]
    lines.append('.section .note.GNU-stack,"",@progbits')
    big = assemble(clang, root, "big", "\n".join(lines) + "\n")

    # Archive-heavy resolution workload: every symbol is referenced from refs.o.
    members_paths = []
    member_dir = root / "members"
    member_dir.mkdir()
    calls = []
    for i in range(members):
        symbol = f"s{i:05d}"
        body = (
            f".text\n.globl {symbol}\n.type {symbol},@function\n"
            f"{symbol}: mov ${i % 1024},%eax; ret\n"
            f".section .note.GNU-stack,\"\",@progbits\n"
        )
        src = member_dir / f"m{i:05d}.s"
        obj = member_dir / f"m{i:05d}.o"
        src.write_text(body)
        must([clang, "--target=x86_64-unknown-linux-gnu", "-c", src, "-o", obj])
        members_paths.append(obj)
        calls.append(f"  call {symbol}")
    refs = assemble(
        clang,
        root,
        "refs",
        ".text\n.globl refs_entry\n.type refs_entry,@function\nrefs_entry:\n"
        + "\n".join(calls)
        + "\n  ret\n.section .note.GNU-stack,\"\",@progbits\n",
    )
    must([ar, "rcs", root / "biglib.a", *members_paths])

    template = {
        "schema": 1,
        "target": TARGET,
        "triple": "x86_64-unknown-linux-gnu",
        "runtime-version": "1.0.0",
        "crt-before": [{"path": str(crt)}],
        "crt-after": [],
        "libraries": [{"path": str(root / "native.a")}, {"path": str(root / "biglib.a")}],
        "provides": [],
        "linker-symbols": [],
    }
    template_path = root / "sdk-template.json"
    template_path.write_text(json.dumps(template))
    sdk = root / "sdk.json"
    must([nvld_bin / "nvld-sdk-bind", template_path, sdk])

    return {
        "crt": crt,
        "app": app_bound,
        "lib": lib_bound,
        "big": big,
        "refs": refs,
        "native_a": root / "native.a",
        "biglib_a": root / "biglib.a",
        "sdk": sdk,
        "objects": [crt, app, lib, host, big, refs],
    }


def nvld_cmd(bin_dir: Path, fixture, output: Path, extra):
    cmd = [
        bin_dir / "nvld-compiler-link",
        "--sdk", fixture["sdk"],
        "--root-package", "demo",
        "--output", output,
        "--application", fixture["app"],
        "--package", fixture["lib"],
        "--native", fixture["big"],
        "--native", fixture["refs"],
    ]
    cmd.extend(str(x) for x in extra)
    return cmd


def parse_nvld(stdout: str):
    lines = [line for line in stdout.splitlines() if line.strip()]
    if not lines:
        raise RuntimeError("nvld produced no JSON")
    return json.loads(lines[-1])


def measure(cmd, iterations, warmup, clear=None, timeout=600, rss_path=None):
    samples = []
    rss_kb = None
    for i in range(warmup + iterations):
        if clear:
            clear()
        start = time.perf_counter_ns()
        result = must(cmd, timeout=timeout)
        elapsed = (time.perf_counter_ns() - start) / 1e6
        if result.returncode != 0:
            raise RuntimeError(result.stderr)
        if i >= warmup:
            samples.append(elapsed)
    if rss_path:
        # One extra run under GNU time for peak RSS; not included in latency samples.
        time_bin = Path("/usr/bin/time")
        if time_bin.exists():
            wrapped = [time_bin, "-f", "%M", "-o", rss_path] + [str(c) for c in cmd]
            result = run(wrapped, timeout=timeout)
            if result.returncode == 0 and rss_path.exists():
                try:
                    rss_kb = int(rss_path.read_text().strip().splitlines()[-1])
                except ValueError:
                    rss_kb = None
    return {
        "samples_ms": samples,
        "median_ms": round(statistics.median(samples), 3),
        "min_ms": round(min(samples), 3),
        "max_ms": round(max(samples), 3),
        "stdev_ms": round(statistics.stdev(samples), 3) if len(samples) > 1 else 0.0,
        "peak_rss_kb": rss_kb,
    }


def executable_ok(path: Path, run_native: bool):
    st = path.stat()
    return st.st_mode & 0o111 == 0o111


def read_trace(path: Path):
    if not path.exists():
        return {}
    try:
        trace = json.loads(path.read_text())
    except Exception:
        return {}
    stats = trace.get("statistics", {})
    phases = {}
    for item in trace.get("timings", []):
        if "phase" in item and "elapsed-ns" in item:
            phases[item["phase"]] = round(item["elapsed-ns"] / 1e6, 3)
    return {
        "phases_ms": phases,
        "n1": stats.get("n1"),
        "n2": stats.get("n2"),
        "n3": stats.get("n3"),
        "resolution": stats.get("resolution"),
        "inputs": stats.get("inputs"),
        "output": stats.get("output"),
        "peak_rss_bytes": stats.get("peak-rss-bytes"),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--nvld-bin", required=True)
    parser.add_argument("--clang", required=True)
    parser.add_argument("--llvm-ar", required=True)
    parser.add_argument("--lld", default=None)
    parser.add_argument("--output", required=True)
    parser.add_argument("--sections", type=int, default=20000)
    parser.add_argument("--members", type=int, default=500)
    parser.add_argument("--iterations", type=int, default=5)
    parser.add_argument("--threads", type=int, default=min(4, os.cpu_count() or 1))
    parser.add_argument("--no-lld", action="store_true")
    parser.add_argument("--no-n2", action="store_true", help="skip the N2 cache cold/hit runs")
    parser.add_argument("--with-n3", action="store_true", help="also run the N3 joint startup-order path")
    parser.add_argument("--no-execute", action="store_true", help="do not run the generated ELF")
    args = parser.parse_args()

    bin_dir = Path(args.nvld_bin).resolve()
    clang = Path(args.clang).resolve()
    ar = Path(args.llvm_ar).resolve()
    lld = Path(args.lld).absolute() if args.lld else None
    out_dir = Path(args.output).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    work = out_dir / "work"
    if work.exists():
        shutil.rmtree(work)
    work.mkdir()

    info = {
        "schema": 1,
        "scope": "NVLD end-to-end link benchmark; median wall time over repeated runs",
        "host": {
            "platform": platform.platform(),
            "machine": platform.machine(),
            "cpu_count": os.cpu_count(),
            "python": sys.version.split()[0],
        },
        "parameters": {
            "sections": args.sections,
            "members": args.members,
            "iterations": args.iterations,
            "threads": args.threads,
            "execute": not args.no_execute,
        },
        "tools": {},
        "runs": [],
        "verification": {},
    }
    for name, path in [("clang", clang), ("llvm-ar", ar)]:
        if path and path.exists():
            r = run([path, "--version"], timeout=30)
            info["tools"][name] = {
                "path": str(path),
                "version": (r.stdout or r.stderr).splitlines()[0] if (r.stdout or r.stderr) else "unknown",
            }
    caps = run([bin_dir / "nvld", "--capabilities"], timeout=30)
    if caps.returncode == 0:
        info["tools"]["nvld"] = parse_nvld(caps.stdout)
    if lld and lld.exists():
        r = run([lld, "--version"], timeout=30)
        info["tools"]["ld.lld"] = {"path": str(lld), "version": (r.stdout or r.stderr).strip()}

    commit = os.environ.get("SOURCE_COMMIT")
    if commit:
        info["source_commit"] = commit

    print(f"[link] generating fixture in {work} ...", flush=True)
    fixture = generate_fixture(work, clang, ar, bin_dir, args.sections, args.members)
    info["workload"] = {
        "sections": args.sections,
        "archive_members": args.members,
        "big_object_bytes": fixture["big"].stat().st_size,
        "archive_bytes": fixture["biglib_a"].stat().st_size,
    }

    # Baseline: N1 off, one thread, no cache.
    baseline_out = out_dir / "program-baseline"
    baseline_trace = out_dir / "trace-baseline.json"
    baseline_map = out_dir / "map-baseline.json"
    baseline_extra = ["--alignment-scan", "off", "--threads", "1", "--trace", baseline_trace]
    if args.with_n3:
        baseline_extra += ["--map", baseline_map]
    baseline_cmd = nvld_cmd(bin_dir, fixture, baseline_out, baseline_extra)
    print("[link] baseline ...", flush=True)
    result = must(baseline_cmd)
    payload = parse_nvld(result.stdout)
    if payload.get("status") != "ok":
        raise RuntimeError(f"baseline link failed: {payload}")
    baseline_digest = sha(baseline_out)
    info["baseline"] = {
        "output": baseline_out.name,
        "size": baseline_out.stat().st_size,
        "sha256": baseline_digest,
        "executable": executable_ok(baseline_out, not args.no_execute),
        "trace": read_trace(baseline_trace),
    }
    if not args.no_execute and sys.platform.startswith("linux") and platform.machine() == "x86_64":
        executed = run([baseline_out], timeout=30)
        info["verification"]["baseline_exit"] = executed.returncode

    modes = [
        ("nvld_n1_off_t1", ["--alignment-scan", "off", "--threads", "1"]),
        ("nvld_n1_on_t1", ["--alignment-scan", "on", "--threads", "1"]),
        (f"nvld_n1_on_t{args.threads}", ["--alignment-scan", "on", "--threads", str(args.threads)]),
        (f"nvld_n1_auto_t{args.threads}", ["--alignment-scan", "auto", "--threads", str(args.threads)]),
    ]
    print("[link] warmup N1 modes ...", flush=True)
    for name, extra in modes:
        must(nvld_cmd(bin_dir, fixture, out_dir / f"warmup-{name}", extra))
    for name, extra in modes:
        output = out_dir / f"program-{name}"
        trace_path = out_dir / f"trace-{name}.json"
        cmd = nvld_cmd(bin_dir, fixture, output, [*extra, "--trace", trace_path])
        print(f"[link] {name} ...", flush=True)
        timing = measure(
            cmd,
            args.iterations,
            1,
            rss_path=(out_dir / "rss.txt" if name == "nvld_n1_off_t1" else None),
        )
        digest = sha(output)
        info["runs"].append(
            {
                "name": name,
                "tool": "nvld",
                "options": extra,
                "output": output.name,
                "size": output.stat().st_size,
                "sha256": digest,
                "byte_equal_baseline": digest == baseline_digest,
                "trace": read_trace(trace_path),
                **timing,
            }
        )

    # N2: cold cache then validated hit.
    if not args.no_n2:
        n2_lean = os.environ.get("N2_FULL", "0") != "1"
        if n2_lean:
            os.environ["NVLD_CERT_LEAN"] = "1"
        cache = out_dir / "cache"
        trace = out_dir / "trace-n2.json"
        n2_out = out_dir / "program-n2"
        n2_label = "nvld_n2_cold_lean" if n2_lean else "nvld_n2_cold"
        n2_hit_label = "nvld_n2_hit_lean" if n2_lean else "nvld_n2_hit"
        n2_cmd = nvld_cmd(
            bin_dir,
            fixture,
            n2_out,
            ["--alignment-scan", "off", "--threads", "1", "--cache-directory", cache, "--trace", trace],
        )
        print("[link] n2 cold ...", flush=True)
        cold = measure(
            n2_cmd, max(3, args.iterations), 0, clear=lambda: shutil.rmtree(cache, ignore_errors=True)
        )
        cold_trace = read_trace(trace)
        print("[link] n2 hit ...", flush=True)
        warm = measure(n2_cmd, args.iterations, 1)
        hit_trace = read_trace(trace)
        n2_digest = sha(n2_out)
        info["runs"].append(
            {
                "name": n2_label,
                "tool": "nvld",
                "options": ["--cache-directory", str(cache)],
                "certificate": "lean" if n2_lean else "full",
                "output": n2_out.name,
                "size": n2_out.stat().st_size,
                "sha256": n2_digest,
                "byte_equal_baseline": n2_digest == baseline_digest,
                "cache_status": cold_trace.get("n2", {}).get("status"),
                "trace": cold_trace,
                **cold,
            }
        )
        info["runs"].append(
            {
                "name": n2_hit_label,
                "tool": "nvld",
                "options": ["--cache-directory", str(cache)],
                "certificate": "lean" if n2_lean else "full",
                "output": n2_out.name,
                "size": n2_out.stat().st_size,
                "sha256": n2_digest,
                "byte_equal_baseline": n2_digest == baseline_digest,
                "cache_status": hit_trace.get("n2", {}).get("status"),
                "trace": hit_trace,
                **warm,
            }
        )
        info["verification"]["n2_hit_status"] = hit_trace.get("n2", {}).get("status")
        info["verification"]["n2_certificate"] = "lean" if n2_lean else "full"
        if n2_lean:
            os.environ.pop("NVLD_CERT_LEAN", None)

    if args.with_n3:
        print("[link] n3 joint startup-order ...", flush=True)
        if not baseline_map.exists():
            raise RuntimeError("N3 requires the baseline link map")
        link_map = json.loads(baseline_map.read_text())
        samples = []
        for obj in link_map.get("objects", []):
            for section in obj.get("sections", []):
                flags = int(section.get("flags", "0x0"), 16)
                if not section.get("kept") or not (flags & 0x2):  # SHF_ALLOC
                    continue
                if flags & (0x1 | 0x400):  # SHF_WRITE / SHF_TLS
                    continue
                if section.get("name") in (".eh_frame", ".eh_frame_hdr"):
                    continue
                for placement in section.get("placements", []):
                    if not placement.get("orderable"):
                        continue
                    length = int(placement.get("input-size", "0x0"), 16)
                    if length == 0:
                        continue
                    samples.append(
                        {
                            "address": placement["address"],
                            "length": length,
                            "kind": "code" if flags & 0x4 else "readonly",
                        }
                    )
        # A real startup profile touches a small hot subset; a uniform profile over every
        # section cannot show a layout gain.  Keep a deterministic, spread-out subset.
        if len(samples) > 32:
            step = max(1, len(samples) // 32)
            samples = samples[::step][:32]
        samples_json = out_dir / "n3-samples.json"
        samples_json.write_text(
            json.dumps(
                {
                    "schema": 1,
                    "target": link_map["target"],
                    "image-digest": link_map["image"]["digest"],
                    "phases": [{"id": "startup", "weight": 1, "page-budget": 3, "samples": samples}],
                }
            )
        )
        profile = out_dir / "n3-profile.json"
        must([bin_dir / "nvld-profile-import", baseline_map, samples_json, profile])
        n3_out = out_dir / "program-n3"
        request_path = out_dir / "request-n3.json"
        base_request = must(
            nvld_cmd(
                bin_dir,
                fixture,
                n3_out,
                ["--alignment-scan", "off", "--threads", "1", "--print-request"],
            )
        ).stdout
        request = json.loads(base_request)
        ext = request["extensions"]["nvc-2.0-static-link"]
        ext.setdefault("optimizations", {})["startup-order"] = {
            "mode": "joint",
            "profile": {"path": str(profile), "digest": "sha256:" + sha(profile)},
            "candidate-budget": 2,
        }
        request["outputs"]["primary"] = str(n3_out)
        request_path.write_text(json.dumps(request))
        n3_trace = out_dir / "trace-n3.json"
        n3_map = out_dir / "map-n3.json"
        n3_cmd = [bin_dir / "nvld", "--request", request_path, "--trace", n3_trace]
        timing = measure(n3_cmd, args.iterations, 1)
        n3_trace_data = read_trace(n3_trace)
        n3_digest = sha(n3_out)
        info["runs"].append(
            {
                "name": "nvld_n3_joint",
                "tool": "nvld",
                "options": ["--request", request_path.name],
                "output": n3_out.name,
                "size": n3_out.stat().st_size,
                "sha256": n3_digest,
                "byte_equal_baseline": n3_digest == baseline_digest,
                "trace": n3_trace_data,
                **timing,
            }
        )
        info["verification"]["n3_profile_samples"] = len(samples)
        info["verification"]["n3"] = n3_trace_data.get("n3")

    if lld and lld.exists() and not args.no_lld:
        lld_out = out_dir / "program-lld"
        lld_cmd = [lld]
        if lld.name == "lld":
            lld_cmd += ["-flavor", "gnu"]
        lld_cmd += [
            "-static",
            "--build-id=none",
            "-o", lld_out,
            fixture["crt"],
            fixture["app"],
            fixture["lib"],
            fixture["big"],
            fixture["refs"],
            fixture["native_a"],
            fixture["biglib_a"],
        ]
        print("[link] ld.lld reference ...", flush=True)
        try:
            timing = measure(lld_cmd, args.iterations, 1)
            info["runs"].append(
                {
                    "name": "lld_reference",
                    "tool": "ld.lld",
                    "options": ["-static", "--build-id=none"],
                    "output": lld_out.name,
                    "size": lld_out.stat().st_size,
                    "sha256": sha(lld_out),
                    "byte_equal_baseline": False,
                    **timing,
                }
            )
        except Exception as exc:
            info["runs"].append({"name": "lld_reference", "tool": "ld.lld", "error": str(exc)})

    info["verification"]["baseline_sha256"] = baseline_digest
    info["verification"]["n1_n2_byte_equal"] = all(
        r.get("byte_equal_baseline", False)
        for r in info["runs"]
        if r["tool"] == "nvld" and not r["name"].startswith("nvld_n3")
    )

    if not args.no_execute and sys.platform.startswith("linux") and platform.machine() == "x86_64":
        executed = {}
        for r in info["runs"]:
            if r["tool"] != "nvld" or "output" not in r:
                continue
            path = out_dir / r["output"]
            if path.exists():
                result = run([path], timeout=30)
                executed[r["name"]] = result.returncode
                r["exit_code"] = result.returncode
        info["verification"]["executed_outputs"] = executed
        info["verification"]["all_exit_42"] = all(code == 42 for code in executed.values()) if executed else None

    (out_dir / "link-results.json").write_text(json.dumps(info, indent=2, ensure_ascii=False))

    lines = [
        "# NVLD link benchmark",
        "",
        f"- Host: `{info['host']['platform']}` / {info['host']['machine']} / {info['host']['cpu_count']} CPUs",
        f"- Workload: {args.sections} sections, {args.members} archive members",
        f"- Iterations: {args.iterations} (median), threads: {args.threads}",
        "",
        "| run | median ms | resolve ms | layout ms | N1 scanned | N2 status | RSS KB | byte-equal |",
        "|---|---:|---:|---:|---:|---|---:|---|",
    ]
    for r in info["runs"]:
        if "error" in r:
            lines.append(f"| {r['name']} | ERROR | | | | | | {r['error'][:80]} |")
            continue
        trace = r.get("trace") or {}
        phases = trace.get("phases_ms", {})
        n1 = trace.get("n1") or {}
        n2 = trace.get("n2") or {}
        cert = n2.get("certificate-bytes")
        n2_text = n2.get("status", "")
        reason = n2.get("reason", "")
        if reason and reason != n2_text:
            n2_text += f" ({reason})"
        if cert:
            n2_text += f" / {int(cert) / (1024 * 1024):.1f} MB"
        lines.append(
            f"| {r['name']} | {r['median_ms']} | {phases.get('resolve', '')} | "
            f"{phases.get('layout', '')} | {n1.get('scanned', '')} | "
            f"{n2_text} | "
            f"{r['peak_rss_kb'] if r['peak_rss_kb'] is not None else ''} | "
            f"{'yes' if r['byte_equal_baseline'] else 'no'} |"
        )
    lines += [
        "",
        f"- baseline output: {info['baseline']['size']} bytes, sha256 `{baseline_digest[:16]}…`",
        f"- executed outputs: {info['verification'].get('executed_outputs', 'not run on this host')}",
        f"- N2 hit status: `{info['verification'].get('n2_hit_status') or 'skipped'}`",
        "- `ld.lld` is a reference only: it does not perform Nova ABI/SDK validation, so this is not a speedup claim.",
        "",
    ]
    if info.get("verification", {}).get("n3"):
        n3 = info["verification"]["n3"]
        lines += [
            f"- N3: evaluated `{n3.get('evaluated')}` candidates, accepted `{n3.get('accepted')}`, "
            f"baseline J `{n3.get('baseline', {}).get('objective') if isinstance(n3.get('baseline'), dict) else n3.get('baseline')}`, "
            f"final J `{n3.get('final', {}).get('objective') if isinstance(n3.get('final'), dict) else n3.get('final')}`, "
            f"improved `{n3.get('improved')}`",
            "",
        ]
    (out_dir / "link-summary.md").write_text("\n".join(lines))
    print("\n".join(lines), flush=True)
    print(f"[link] wrote {out_dir / 'link-results.json'}", flush=True)


if __name__ == "__main__":
    main()
