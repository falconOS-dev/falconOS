#!/usr/bin/env python3
"""Create the FAT16 EFI System Partition image used by the ISO.

Usage: mkfat.py <output.img> <BOOTX64.EFI>

The image is deliberately small and deterministic.  It is not a general
mkfs: it only creates the directory tree needed by the UEFI firmware:

    /EFI/BOOT/BOOTX64.EFI
"""

from __future__ import annotations

import math
import struct
import sys
from pathlib import Path

SECTOR_SIZE = 512
TOTAL_SECTORS = 8192          # 4 MiB
RESERVED_SECTORS = 1
NUM_FATS = 2
ROOT_ENTRIES = 512
SECTORS_PER_CLUSTER = 1
ROOT_SECTORS = (ROOT_ENTRIES * 32 + SECTOR_SIZE - 1) // SECTOR_SIZE

# 2026-01-01 00:00:00, FAT epoch is 1980.
FAT_DATE = ((2026 - 1980) << 9) | (1 << 5) | 1
FAT_TIME = 0


def le16(value: int) -> bytes:
    return struct.pack("<H", value & 0xFFFF)


def le32(value: int) -> bytes:
    return struct.pack("<I", value & 0xFFFFFFFF)


def solve_geometry() -> tuple[int, int, int]:
    """Return (fat_sectors, data_start, cluster_count)."""
    fat_sectors = 32
    while True:
        data_start = RESERVED_SECTORS + NUM_FATS * fat_sectors + ROOT_SECTORS
        clusters = TOTAL_SECTORS - data_start
        needed = math.ceil((clusters + 2) * 2 / SECTOR_SIZE)
        if needed <= fat_sectors:
            return fat_sectors, data_start, clusters
        fat_sectors = needed


FAT_SECTORS, DATA_START, CLUSTER_COUNT = solve_geometry()


def dir_entry(name11: bytes, attr: int, cluster: int, size: int = 0) -> bytes:
    assert len(name11) == 11
    entry = bytearray(32)
    entry[0:11] = name11
    entry[11] = attr
    entry[12] = 0
    entry[13] = 0
    entry[14:16] = le16(FAT_TIME)
    entry[16:18] = le16(FAT_DATE)
    entry[18:20] = le16(FAT_DATE)
    entry[20:22] = le16(cluster >> 16)
    entry[22:24] = le16(FAT_TIME)
    entry[24:26] = le16(FAT_DATE)
    entry[26:28] = le16(cluster & 0xFFFF)
    entry[28:32] = le32(size)
    return bytes(entry)


def name83(base: bytes, ext: bytes = b"") -> bytes:
    return base.ljust(8, b" ")[:8] + ext.ljust(3, b" ")[:3]


def cluster_offset(cluster: int) -> int:
    assert cluster >= 2
    return (DATA_START + (cluster - 2)) * SECTOR_SIZE


def build_fat(chain_pairs: list[tuple[int, int]]) -> bytearray:
    fat = bytearray(FAT_SECTORS * SECTOR_SIZE)
    entries = [0] * (FAT_SECTORS * SECTOR_SIZE // 2)
    entries[0] = 0xFFF8
    entries[1] = 0xFFFF
    for cluster, value in chain_pairs:
        entries[cluster] = value
    for index, value in enumerate(entries):
        fat[index * 2:index * 2 + 2] = le16(value)
    return fat


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__.strip())
        return 2

    output = Path(sys.argv[1])
    efi_binary = Path(sys.argv[2]).read_bytes()
    if not efi_binary:
        print("error: empty EFI binary", file=sys.stderr)
        return 1

    efi_clusters = math.ceil(len(efi_binary) / SECTOR_SIZE)
    if efi_clusters > CLUSTER_COUNT - 2:
        print("error: EFI binary does not fit in image", file=sys.stderr)
        return 1

    efi_dir_cluster = 2
    boot_dir_cluster = 3
    file_start_cluster = 4
    file_clusters = list(
        range(file_start_cluster, file_start_cluster + efi_clusters)
    )

    chains: list[tuple[int, int]] = [
        (efi_dir_cluster, 0xFFFF),
        (boot_dir_cluster, 0xFFFF),
    ]
    for index, cluster in enumerate(file_clusters):
        next_cluster = (
            file_clusters[index + 1]
            if index + 1 < len(file_clusters)
            else 0xFFFF
        )
        chains.append((cluster, next_cluster))

    image = bytearray(TOTAL_SECTORS * SECTOR_SIZE)

    boot = bytearray(SECTOR_SIZE)
    boot[0:3] = b"\xEB\x3C\x90"
    boot[3:11] = b"FALCONOS"
    boot[11:13] = le16(SECTOR_SIZE)
    boot[13] = SECTORS_PER_CLUSTER
    boot[14:16] = le16(RESERVED_SECTORS)
    boot[16] = NUM_FATS
    boot[17:19] = le16(ROOT_ENTRIES)
    boot[19:21] = le16(TOTAL_SECTORS if TOTAL_SECTORS < 65536 else 0)
    boot[21] = 0xF8
    boot[22:24] = le16(FAT_SECTORS)
    boot[24:26] = le16(32)
    boot[26:28] = le16(64)
    boot[28:32] = le32(0)
    boot[32:36] = le32(TOTAL_SECTORS)
    boot[36] = 0x80
    boot[37] = 0
    boot[38] = 0x29
    boot[39:43] = le32(0xFA1C0DE)
    boot[43:54] = b"FALCONOS   "
    boot[54:62] = b"FAT16   "
    boot[62:510] = b"\x90" * (510 - 62)
    boot[510:512] = b"\x55\xAA"
    image[0:SECTOR_SIZE] = boot

    fat = build_fat(chains)
    for copy in range(NUM_FATS):
        offset = (RESERVED_SECTORS + copy * FAT_SECTORS) * SECTOR_SIZE
        image[offset:offset + len(fat)] = fat

    root_offset = (RESERVED_SECTORS + NUM_FATS * FAT_SECTORS) * SECTOR_SIZE
    root = bytearray(ROOT_SECTORS * SECTOR_SIZE)
    root[0:32] = dir_entry(b"FALCONOS   ", 0x08, 0, 0)
    root[32:64] = dir_entry(name83(b"EFI"), 0x10, efi_dir_cluster, 0)
    image[root_offset:root_offset + len(root)] = root

    efi_dir = bytearray(SECTOR_SIZE)
    efi_dir[0:32] = dir_entry(b".          ", 0x10, efi_dir_cluster, 0)
    efi_dir[32:64] = dir_entry(b"..         ", 0x10, 0, 0)
    efi_dir[64:96] = dir_entry(
        name83(b"BOOT"), 0x10, boot_dir_cluster, 0
    )
    offset = cluster_offset(efi_dir_cluster)
    image[offset:offset + SECTOR_SIZE] = efi_dir

    boot_dir = bytearray(SECTOR_SIZE)
    boot_dir[0:32] = dir_entry(b".          ", 0x10, boot_dir_cluster, 0)
    boot_dir[32:64] = dir_entry(
        b"..         ", 0x10, efi_dir_cluster, 0
    )
    boot_dir[64:96] = dir_entry(
        name83(b"BOOTX64", b"EFI"),
        0x20,
        file_start_cluster,
        len(efi_binary),
    )
    offset = cluster_offset(boot_dir_cluster)
    image[offset:offset + SECTOR_SIZE] = boot_dir

    for index, cluster in enumerate(file_clusters):
        start = index * SECTOR_SIZE
        chunk = efi_binary[start:start + SECTOR_SIZE]
        offset = cluster_offset(cluster)
        image[offset:offset + len(chunk)] = chunk

    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(image)
    print(
        f"mkfat: {output} ({len(image)} bytes, FAT16, "
        f"{len(efi_binary)} byte EFI binary)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
