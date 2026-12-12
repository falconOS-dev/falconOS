#!/usr/bin/env python3
"""Fetch Realtek's RTL8852B Wi-Fi firmware from the linux-firmware project.

The firmware is a vendor binary, redistributable unmodified under Realtek's
licence (third_party/rtw89/LICENCE.rtlwifi_firmware.txt).  It is not stored
in this repository; this tool downloads it and checks a pinned SHA-256, so a
corrupted or swapped file is never put into a boot image.

Usage:  fetch_rtw89_fw.py [destination-directory]
Default destination: E:/falconOS-fw
"""

from __future__ import annotations

import hashlib
import sys
import time
import urllib.request
from pathlib import Path

NAME = "rtw8852b_fw-2.bin"
SHA256 = "0b8b054e2e4ac0a5643bb13ad4618d0f1f369a02720602afb9ff0c8ec987aaba"
URL = ("https://gitlab.com/kernel-firmware/linux-firmware/-/raw/main/rtw89/"
       + NAME)


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> int:
    destination = Path(sys.argv[1] if len(sys.argv) > 1 else "E:/falconOS-fw")
    destination.mkdir(parents=True, exist_ok=True)
    target = destination / NAME

    if target.exists() and sha256(target) == SHA256:
        print(f"fetch_rtw89_fw: {target} already present and verified")
        return 0

    last_error = ""
    for attempt in range(1, 6):
        try:
            with urllib.request.urlopen(URL, timeout=60) as response:
                data = response.read()
            if hashlib.sha256(data).hexdigest() != SHA256:
                last_error = "downloaded file does not match the pinned SHA-256"
                break
            target.write_bytes(data)
            print(f"fetch_rtw89_fw: wrote {target} ({len(data)} bytes, verified)")
            return 0
        except OSError as error:
            last_error = str(error)
            time.sleep(4 * attempt)

    print(f"fetch_rtw89_fw: FAILED: {last_error}", file=sys.stderr)
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
