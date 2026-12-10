#!/usr/bin/env python3
"""Combine split OVMF code/vars images into one 4 MiB pflash image.

Usage: mkfirmware.py <out.fd> <code.fd> [vars.fd]

The split layout is vars first (low addresses), then code.  The reset vector
lives at the very top of the code image.
"""

from __future__ import annotations

import sys
from pathlib import Path

FLASH_SIZE = 4 * 1024 * 1024


def main() -> int:
    if len(sys.argv) not in (3, 4):
        print(__doc__.strip())
        return 2

    output = Path(sys.argv[1])
    code = Path(sys.argv[2])
    vars_path = Path(sys.argv[3]) if len(sys.argv) == 4 else None

    data = b""
    if vars_path is not None and vars_path.exists():
        data += vars_path.read_bytes()
    data += code.read_bytes()

    if len(data) != FLASH_SIZE:
        print(
            f"error: combined firmware is {len(data)} bytes, "
            f"expected {FLASH_SIZE}",
            file=sys.stderr,
        )
        return 1

    if output.exists() and output.read_bytes() == data:
        print(f"mkfirmware: {output} unchanged")
        return 0

    output.write_bytes(data)
    print(f"mkfirmware: {output} ({len(data)} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
