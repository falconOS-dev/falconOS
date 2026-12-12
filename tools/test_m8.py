#!/usr/bin/env python3
"""Targeted M8 QEMU run (CD case): TLS 1.3 + signed package.

The full test_iso suite covers the same boot; this target is a faster loop
while working on M8.
"""

from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import test_iso
from tls_test_server import TlsPackageServer

REQUIRED = [
    b"falconOS: M4 core OK",
    b"falconOS: M7 core OK",
    b"falconOS: M8 tls OK",
    b"falconOS: M8 package OK",
    b"falconOS: M8 core OK",
]


def main() -> int:
    test_iso.BUILD.mkdir(parents=True, exist_ok=True)
    qemu = test_iso.find_qemu()
    code, vars_path = test_iso.find_ovmf()
    firmware = test_iso.load_firmware(code, vars_path)

    try:
        test_iso.DnsResponder()
        test_iso.TcpEchoServer()
        TlsPackageServer()
    except OSError as exc:
        print(f"error: cannot start host peers: {exc}", file=sys.stderr)
        return 1

    missing, serial_text, error_text = test_iso.run_case(
        "m8-cdrom", qemu, firmware, ["-cdrom", str(test_iso.ISO), "-boot", "d"]
    )
    print("--- serial [m8] ---")
    print(serial_text, end="" if serial_text.endswith("\n") else "\n")
    if error_text:
        print("--- qemu stderr [m8] ---")
        print(error_text, end="" if error_text.endswith("\n") else "\n")

    absent = [marker.decode() for marker in REQUIRED
              if marker.decode() not in serial_text]
    if absent:
        print("test_m8: FAIL (missing: " + ", ".join(absent) + ")",
              file=sys.stderr)
        return 1
    print("test_m8: PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
