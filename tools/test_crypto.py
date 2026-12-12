#!/usr/bin/env python3
"""Host-side vector tests for kernel/crypto.cpp (M8 primitives)."""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("FALCON_BUILD", r"E:\falconOS-build"))
BINARY = BUILD / "test_crypto.exe"


def find_cxx() -> str:
    for candidate in (
        os.environ.get("CXX"),
        shutil.which("clang++"),
        r"E:\falconOS-tools\llvm-mingw\llvm-mingw-20261202-ucrt-x86_64\bin\clang++.exe",
    ):
        if candidate and Path(candidate).exists():
            return candidate
    raise SystemExit("error: clang++ not found; set CXX")


def main() -> int:
    BUILD.mkdir(parents=True, exist_ok=True)
    compiler = find_cxx()
    command = [
        compiler,
        "-std=c++20",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror",
        f"-I{ROOT / 'common'}",
        f"-I{ROOT / 'kernel'}",
        str(ROOT / "tools" / "test_crypto_host.cpp"),
        str(ROOT / "kernel" / "crypto.cpp"),
        "-o",
        str(BINARY),
    ]
    build = subprocess.run(command, cwd=ROOT, text=True,
                           capture_output=True)
    if build.returncode != 0:
        print(build.stdout, file=sys.stderr)
        print(build.stderr, file=sys.stderr)
        return build.returncode
    run = subprocess.run([str(BINARY)], cwd=ROOT, text=True)
    return run.returncode


if __name__ == "__main__":
    raise SystemExit(main())
