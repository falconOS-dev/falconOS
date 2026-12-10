#!/usr/bin/env python3
"""mkfs for FalconFS v1 scratch images.

Creates a *new file* image. Requires explicit erase confirmation. Never opens
block devices. See docs/FILESYSTEM.md.
"""

from __future__ import annotations

import argparse
import struct
from pathlib import Path

SECTOR_SIZE = 512
SUPER_MAGIC = 0x31465346  # FSF1
RECORD_MAGIC = 0x314C5246
COMMIT_MAGIC = 0x31434D43
VERSION = 1
LOG_START = 1


def mkfs_falconfs(output: Path, size: int = 1024 * 1024,
                  confirm_erase: bool = False) -> None:
    if not confirm_erase:
        raise PermissionError("explicit erase confirmation required (--confirm-erase)")
    if size < (LOG_START + 4) * SECTOR_SIZE:
        raise ValueError("image too small")
    if size % SECTOR_SIZE != 0:
        raise ValueError("image size must be a multiple of 512")

    image = bytearray(size)
    sector_count = size // SECTOR_SIZE
    superblock = bytearray(SECTOR_SIZE)
    struct.pack_into("<IIIIII", superblock, 0,
                     SUPER_MAGIC, VERSION, SECTOR_SIZE, LOG_START,
                     sector_count & 0xFFFFFFFF, 0)
    image[0:SECTOR_SIZE] = superblock
    image[SECTOR_SIZE:SECTOR_SIZE * 2] = bytes(SECTOR_SIZE)  # invalid log head
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(image)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--size", type=int, default=1024 * 1024)
    parser.add_argument("--confirm-erase", action="store_true",
                        help="REQUIRED: permission to erase/create this scratch file")
    args = parser.parse_args()
    mkfs_falconfs(args.image, args.size, args.confirm_erase)
    print(f"mkfs_falconfs: {args.image} ({args.size} bytes, empty FalconFS v1)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
