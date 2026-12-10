#!/usr/bin/env python3
"""Build a deterministic NVLD release archive from a staged install tree.

The staged tree is produced by `cmake --install`.  This script adds the
release metadata and checksums, then writes a reproducible tar.gz or zip.
It does not build NVLD or invent performance numbers; signing is optional
and only runs when a GPG key is provided.
"""

from __future__ import annotations

import argparse
import gzip
import hashlib
import json
import os
import platform
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from datetime import datetime, timezone
from pathlib import Path
from typing import NoReturn

BINARIES = (
    "nvld",
    "nvld-profile-import",
    "nvld-sdk-inspect",
    "nvld-sdk-bind",
    "nvld-object-bind",
    "nvld-compiler-link",
)
DOC_FILES = (
    "README.md",
    "docs/building.md",
    "docs/releasing.md",
    "docs/benchmark-report-2026-12-10.md",
)
TARGET = "x86_64-unknown-linux-gnu"


def run(command: list[str], cwd: Path | None = None) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [str(part) for part in command],
        cwd=cwd,
        text=True,
        capture_output=True,
    )


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def fail(message: str) -> NoReturn:
    print(f"error: {message}", file=sys.stderr)
    raise SystemExit(1)


def detect_platform() -> str:
    if sys.platform.startswith("linux"):
        return "linux"
    if sys.platform == "darwin":
        return "macos"
    if sys.platform in {"win32", "cygwin"}:
        return "windows"
    fail(f"unsupported host platform: {sys.platform}")


def detect_arch() -> str:
    machine = platform.machine().lower()
    aliases = {
        "amd64": "x86_64",
        "x86_64": "x86_64",
        "arm64": "arm64",
        "aarch64": "arm64",
    }
    return aliases.get(machine, machine)


def git_output(repo: Path, *args: str) -> str:
    result = run(["git", *args], cwd=repo)
    if result.returncode:
        fail(f"git {' '.join(args)} failed: {result.stderr.strip()}")
    return result.stdout.strip()


def source_date_epoch(repo: Path, explicit: int | None) -> int:
    if explicit is not None:
        return explicit
    value = os.environ.get("SOURCE_DATE_EPOCH")
    if value:
        try:
            return int(value)
        except ValueError:
            fail("SOURCE_DATE_EPOCH must be an integer")
    return int(git_output(repo, "log", "-1", "--format=%ct"))


def capabilities(binary: Path) -> dict:
    result = run([binary, "--capabilities"])
    if result.returncode:
        fail(f"{binary} --capabilities failed: {result.stderr.strip()}")
    lines = [line for line in result.stdout.splitlines() if line.strip()]
    if not lines:
        fail(f"{binary} --capabilities produced no JSON")
    try:
        return json.loads(lines[-1])
    except json.JSONDecodeError as error:
        fail(f"invalid capabilities JSON: {error}")


def write_json(path: Path, payload: dict) -> None:
    path.write_text(json.dumps(payload, indent=2, sort_keys=True) + "\n", encoding="utf-8")


def copy_docs(stage: Path, repo: Path) -> None:
    destination = stage / "share" / "doc" / "nvld"
    destination.mkdir(parents=True, exist_ok=True)
    for relative in DOC_FILES:
        source = repo / relative
        if not source.is_file():
            fail(f"missing documentation file: {source}")
        target = destination / Path(relative).name
        shutil.copy2(source, target)


def write_checksums(stage: Path) -> Path:
    checksum_path = stage / "SHA256SUMS"
    rows = []
    for path in sorted(stage.rglob("*")):
        if not path.is_file() or path == checksum_path or path.name.endswith(".asc"):
            continue
        rows.append(f"{sha256(path)}  {path.relative_to(stage).as_posix()}")
    checksum_path.write_text("\n".join(rows) + "\n", encoding="utf-8")
    return checksum_path


def deterministic_tar(stage: Path, output: Path, prefix: str, epoch: int) -> None:
    with tempfile.NamedTemporaryFile(prefix="nvld-release-", suffix=".tar",
                                     dir=str(output.parent), delete=False) as raw:
        raw_path = Path(raw.name)
    try:
        with tarfile.open(raw_path, "w", format=tarfile.PAX_FORMAT) as archive:
            for path in sorted(stage.rglob("*")):
                relative = path.relative_to(stage).as_posix()
                info = archive.gettarinfo(str(path), arcname=f"{prefix}/{relative}")
                info.uid = 0
                info.gid = 0
                info.uname = "root"
                info.gname = "root"
                info.mtime = epoch
                mode = 0o755 if path.is_file() and os.access(path, os.X_OK) else 0o644
                if path.is_dir():
                    info.mode = 0o755
                else:
                    info.mode = mode
                if path.is_file():
                    with path.open("rb") as handle:
                        archive.addfile(info, handle)
                else:
                    archive.addfile(info)
        with raw_path.open("rb") as source, gzip.GzipFile(
            filename=str(output), mode="wb", compresslevel=9, mtime=epoch
        ) as destination:
            shutil.copyfileobj(source, destination)
    finally:
        raw_path.unlink(missing_ok=True)


def deterministic_zip(stage: Path, output: Path, prefix: str, epoch: int) -> None:
    date_time = datetime.fromtimestamp(max(epoch, 315532800), tz=timezone.utc).timetuple()[:6]
    with zipfile.ZipFile(output, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for path in sorted(stage.rglob("*")):
            relative = path.relative_to(stage).as_posix()
            info = zipfile.ZipInfo(f"{prefix}/{relative}", date_time=date_time)
            info.create_system = 3
            info.external_attr = (0o755 if path.is_dir() or os.access(path, os.X_OK) else 0o644) << 16
            if path.is_dir():
                info.external_attr |= 0x10
                archive.writestr(info, b"")
            else:
                archive.writestr(info, path.read_bytes())


def sign_file(path: Path, key: str) -> Path:
    signature = path.with_name(path.name + ".asc")
    result = run(["gpg", "--batch", "--yes", "--armor", "--detach-sign",
                  "--local-user", key, "--output", signature, path])
    if result.returncode:
        fail(f"gpg signing failed: {result.stderr.strip()}")
    return signature


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", required=True, help="install prefix produced by cmake --install")
    parser.add_argument("--output", required=True, help="output directory for archives")
    parser.add_argument("--repo-root", default=str(Path(__file__).resolve().parents[1]))
    parser.add_argument("--version", help="release version without the v prefix")
    parser.add_argument("--tag", help="git tag, for example v0.1.0")
    parser.add_argument("--platform", help="override detected host platform")
    parser.add_argument("--arch", help="override detected host architecture")
    parser.add_argument("--format", choices=("tar.gz", "zip"), help="archive format")
    parser.add_argument("--source-date-epoch", type=int, help="reproducible archive timestamp")
    parser.add_argument("--gpg-key", help="optional GPG key id for SHA256SUMS.asc")
    parser.add_argument("--require-clean", action="store_true",
                        help="refuse to package a dirty git worktree")
    parser.add_argument("--source-archive", action="store_true",
                        help="also emit a git archive of the source tree")
    args = parser.parse_args()

    repo = Path(args.repo_root).resolve()
    stage = Path(args.stage).resolve()
    output = Path(args.output).resolve()
    if not stage.is_dir():
        fail(f"stage directory does not exist: {stage}")
    if not (stage / "bin").is_dir():
        fail(f"stage directory has no bin/: {stage}")
    output.mkdir(parents=True, exist_ok=True)

    if args.require_clean:
        dirty = git_output(repo, "status", "--porcelain")
        if dirty:
            fail("git worktree is dirty; commit or stash changes before packaging")

    tool = stage / "bin" / "nvld"
    if not tool.is_file():
        fail(f"missing nvld binary: {tool}")
    for name in BINARIES:
        binary = stage / "bin" / name
        if not binary.is_file():
            fail(f"missing release binary: {binary}")
    copy_docs(stage, repo)

    caps = capabilities(tool)
    version = args.version or str(caps.get("version", "unknown"))
    if args.version and str(caps.get("version")) != args.version:
        fail(f"binary version {caps.get('version')} does not match requested {args.version}")
    platform_name = args.platform or detect_platform()
    arch = args.arch or detect_arch()
    epoch = source_date_epoch(repo, args.source_date_epoch)
    commit = git_output(repo, "rev-parse", "HEAD")
    tag = args.tag or ""
    if tag and tag.startswith("v"):
        tag_version = tag[1:]
        if tag_version != version:
            fail(f"tag {tag} does not match binary version {version}")

    info = {
        "schema": 1,
        "tool": "nvld",
        "version": version,
        "tag": tag,
        "commit": commit,
        "source-date-epoch": epoch,
        "built-at": datetime.fromtimestamp(epoch, tz=timezone.utc).isoformat(),
        "host": {
            "platform": platform_name,
            "machine": platform.machine(),
            "python": sys.version.split()[0],
        },
        "target": TARGET,
        "capabilities": caps,
        "build": {
            "github-run-id": os.environ.get("GITHUB_RUN_ID"),
            "github-workflow": os.environ.get("GITHUB_WORKFLOW"),
            "github-sha": os.environ.get("GITHUB_SHA"),
        },
    }
    write_json(stage / "SOURCE_INFO.json", info)
    checksums = write_checksums(stage)
    if args.gpg_key:
        sign_file(checksums, args.gpg_key)

    stem = f"nvld-{version}-{platform_name}-{arch}"
    archive_format = args.format or ("zip" if platform_name == "windows" else "tar.gz")
    archive = output / f"{stem}.{archive_format}"
    if archive_format == "zip":
        deterministic_zip(stage, archive, stem, epoch)
    else:
        deterministic_tar(stage, archive, stem, epoch)
    archive_checksum = sha256(archive)
    (output / f"{archive.name}.sha256").write_text(
        f"{archive_checksum}  {archive.name}\n", encoding="utf-8"
    )

    sources = None
    if args.source_archive:
        sources = output / f"{stem}-src.tar.gz"
        result = run(["git", "archive", "--format=tar.gz",
                      f"--prefix={stem}/", "-o", sources, "HEAD"], cwd=repo)
        if result.returncode:
            fail(f"git archive failed: {result.stderr.strip()}")

    summary = {
        "archive": str(archive),
        "archive_sha256": archive_checksum,
        "checksums": str(checksums),
        "version": version,
        "platform": platform_name,
        "arch": arch,
        "source_archive": str(sources) if sources else None,
    }
    print(json.dumps(summary, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
