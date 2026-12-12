#!/usr/bin/env python3
"""Host-side TLS 1.3 + package signature test.

Compiles kernel/tls.cpp and kernel/crypto.cpp against a BSD-socket shim and
connects to the same Python TLS server the QEMU test uses.  This gives fast
coverage of the record layer and key schedule without booting an OS.
"""

from __future__ import annotations

import os
import shutil
import socket
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("FALCON_BUILD", r"E:\falconOS-build"))
BINARY = BUILD / "test_tls_host.exe"
sys.path.insert(0, str(Path(__file__).resolve().parent))

import falcon_crypto  # noqa: E402
from tls_test_server import TlsPackageServer  # noqa: E402


def find_cxx() -> str:
    for candidate in (
        os.environ.get("CXX"),
        shutil.which("clang++"),
        r"E:\falconOS-tools\llvm-mingw\llvm-mingw-20261202-ucrt-x86_64\bin\clang++.exe",
    ):
        if candidate and Path(candidate).exists():
            return candidate
    raise SystemExit("error: clang++ not found; set CXX")


def free_port() -> int:
    probe = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    probe.bind(("127.0.0.1", 0))
    port = probe.getsockname()[1]
    probe.close()
    return port


def main() -> int:
    BUILD.mkdir(parents=True, exist_ok=True)
    compiler = find_cxx()
    command = [
        compiler,
        "-std=c++20",
        "-O1",
        "-Wall",
        "-Wextra",
        "-Werror",
        f"-I{ROOT / 'common'}",
        f"-I{ROOT / 'kernel'}",
        str(ROOT / "tools" / "test_tls_host.cpp"),
        str(ROOT / "kernel" / "tls.cpp"),
        str(ROOT / "kernel" / "crypto.cpp"),
        "-lws2_32",
        "-o",
        str(BINARY),
    ]
    build = subprocess.run(command, cwd=ROOT, text=True,
                           capture_output=True)
    if build.returncode != 0:
        print(build.stdout, file=sys.stderr)
        print(build.stderr, file=sys.stderr)
        return build.returncode

    port = free_port()
    server = TlsPackageServer(port)
    run = subprocess.run(
        [str(BINARY), falcon_crypto.TEST_PUBLIC.hex(), str(port)],
        cwd=ROOT,
        text=True,
        capture_output=True,
        timeout=120,
    )
    print(run.stdout, end="")
    if run.stderr:
        print(run.stderr, file=sys.stderr)
    if run.returncode != 0:
        return run.returncode
    if "package signature OK" not in run.stdout:
        print("test_tls: FAIL (package signature not verified)",
              file=sys.stderr)
        return 1
    if server.connections != 1:
        print(f"test_tls: FAIL (server connections={server.connections})",
              file=sys.stderr)
        return 1
    print("test_tls: PASS (TLS 1.3 + signed package over host sockets)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
