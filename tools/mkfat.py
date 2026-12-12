#!/usr/bin/env python3
"""Create the FAT16 EFI System Partition image used by the ISO.

Usage:
    mkfat.py <output.img> <host-file> <fat-path> [<host-file> <fat-path> ...]

Examples:
    mkfat.py build/esp.img build/BOOTX64.EFI EFI/BOOT/BOOTX64.EFI \
            build/FALCON/KERNEL.ELF FALCON/KERNEL.ELF

The image is deliberately small and deterministic.  It is not a general
mkfs: FAT16 with 512-byte clusters, two FATs, and one directory cluster
per directory.  Names that fit 8.3 are written uppercase; longer names get
VFAT long-name entries plus a generated short alias (as on a Windows ESP).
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


def fail(message: str) -> None:
    print(f"mkfat: error: {message}", file=sys.stderr)
    raise SystemExit(1)


def name83(component: str) -> bytes:
    base, dot, ext = component.rpartition(".")
    if not dot:
        base, ext = component, ""
    if not base or len(base) > 8 or len(ext) > 3:
        fail(f"not an 8.3 name: {component!r}")
    for char in base + ext:
        if not (char.isalnum() or char in "_-$~!#%&'()@^`{}"):
            fail(f"unsupported character in 8.3 name: {component!r}")
    return (
        base.upper().ljust(8, " ").encode("ascii")
        + ext.upper().ljust(3, " ").encode("ascii")
    )


def fits_83(component: str) -> bool:
    base, dot, ext = component.rpartition(".")
    if not dot:
        base, ext = component, ""
    if not base or len(base) > 8 or len(ext) > 3:
        return False
    return all(c.isalnum() or c in "_-$~!#%&'()@^`{}" for c in base + ext)


def short_alias(component: str, taken: set[bytes]) -> bytes:
    """Generate an 8.3 alias such as MICROS~1 for a long name."""
    base, dot, ext = component.rpartition(".")
    if not dot:
        base, ext = component, ""
    clean = "".join(c for c in base.upper() if c.isalnum() or c in "_-$")
    ext_clean = "".join(c for c in ext.upper() if c.isalnum())[:3]
    for number in range(1, 100):
        tail = f"~{number}"
        name = (clean[: 8 - len(tail)] + tail).ljust(8, " ")
        alias = name.encode("ascii") + ext_clean.ljust(3, " ").encode("ascii")
        if alias not in taken:
            taken.add(alias)
            return alias
    fail(f"cannot make a short name for {component!r}")
    raise AssertionError


def lfn_checksum(short11: bytes) -> int:
    total = 0
    for byte in short11:
        total = (((total & 1) << 7) + (total >> 1) + byte) & 0xFF
    return total


def lfn_entries(long_name: str, short11: bytes) -> bytes:
    """VFAT long-name directory entries, in on-disk (reverse) order."""
    units = long_name.encode("utf-16-le")
    chars = [units[i] | (units[i + 1] << 8) for i in range(0, len(units), 2)]
    chars.append(0x0000)
    while len(chars) % 13:
        chars.append(0xFFFF)
    checksum = lfn_checksum(short11)
    count = len(chars) // 13
    out = bytearray()
    for index in range(count, 0, -1):
        part = chars[(index - 1) * 13: index * 13]
        entry = bytearray(32)
        entry[0] = index | (0x40 if index == count else 0)
        entry[11] = 0x0F
        entry[13] = checksum
        for slot, offset in enumerate((1, 3, 5, 7, 9)):
            entry[offset:offset + 2] = le16(part[slot])
        for slot, offset in enumerate((14, 16, 18, 20, 22, 24)):
            entry[offset:offset + 2] = le16(part[5 + slot])
        for slot, offset in enumerate((28, 30)):
            entry[offset:offset + 2] = le16(part[11 + slot])
        out += entry
    return bytes(out)


def dot_entry(name: str, cluster: int) -> bytes:
    return dir_entry(name.encode("ascii").ljust(11, b" "), 0x10, cluster, 0)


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


def normalize(path: str) -> tuple[str, ...]:
    parts = tuple(part for part in path.replace("\\", "/").split("/") if part)
    if not parts:
        fail(f"empty FAT path: {path!r}")
    for part in parts:
        if len(part) > 255 or any(c in '\\/:*?"<>|' for c in part):
            fail(f"unsupported file name: {part!r}")
    return parts


class FatImage:
    def __init__(self) -> None:
        self.image = bytearray(TOTAL_SECTORS * SECTOR_SIZE)
        self.fat = [0] * (FAT_SECTORS * SECTOR_SIZE // 2)
        self.fat[0] = 0xFFF8
        self.fat[1] = 0xFFFF
        self.next_cluster = 2
        self.directories: dict[tuple[str, ...], int] = {(): 0}
        self.files: list[tuple[tuple[str, ...], str, int, int]] = []

    def allocate_chain(self, count: int) -> list[int]:
        if count == 0:
            return []
        chain = list(range(self.next_cluster, self.next_cluster + count))
        self.next_cluster += count
        if chain[-1] > CLUSTER_COUNT + 1:
            fail("image is full")
        for index, cluster in enumerate(chain):
            following = chain[index + 1] if index + 1 < len(chain) else 0xFFFF
            self.fat[cluster] = following
        return chain

    def cluster_offset(self, cluster: int) -> int:
        if cluster < 2:
            fail(f"invalid cluster {cluster}")
        return (DATA_START + (cluster - 2)) * SECTOR_SIZE

    def write_cluster(self, cluster: int, data: bytes) -> None:
        if len(data) > SECTOR_SIZE:
            fail("directory cluster overflow")
        offset = self.cluster_offset(cluster)
        self.image[offset:offset + len(data)] = data

    def add_file(self, fat_path: str, host_path: Path, data: bytes) -> None:
        parts = normalize(fat_path)
        parent = parts[:-1]
        name = parts[-1]
        if parent not in self.directories:
            fail(f"missing directory for {fat_path!r}")
        for existing_parent, existing_name, _, _ in self.files:
            if existing_parent == parent and existing_name == name:
                fail(f"duplicate FAT path: {fat_path!r}")
        clusters = self.allocate_chain(math.ceil(len(data) / SECTOR_SIZE))
        first = clusters[0] if clusters else 0
        for index, cluster in enumerate(clusters):
            start = index * SECTOR_SIZE
            self.write_cluster(cluster, data[start:start + SECTOR_SIZE])
        self.files.append((parent, name, first, len(data)))

    def child_directories(
        self, parent: tuple[str, ...]
    ) -> list[tuple[str, ...]]:
        return sorted(
            path
            for path in self.directories
            if len(path) == len(parent) + 1 and path[:-1] == parent
        )

    def child_files(self, parent: tuple[str, ...]) -> list[tuple[str, int, int]]:
        return sorted(
            (name, first, size)
            for file_parent, name, first, size in self.files
            if file_parent == parent
        )

    def build_directory(self, path: tuple[str, ...]) -> bytes:
        entries = bytearray()
        if path:
            parent = 0 if len(path) == 1 else self.directories[path[:-1]]
            entries += dot_entry(".", self.directories[path])
            entries += dot_entry("..", parent)
        else:
            entries += dir_entry(b"FALCONOS   ", 0x08, 0, 0)

        taken: set[bytes] = set()

        def short_for(component: str) -> tuple[bytes, bytes]:
            if fits_83(component):
                short = name83(component)
                taken.add(short)
                return short, b""
            short = short_alias(component, taken)
            return short, lfn_entries(component, short)

        for child in self.child_directories(path):
            short, long_entries = short_for(child[-1])
            entries += long_entries
            entries += dir_entry(short, 0x10, self.directories[child], 0)
        for name, first, size in self.child_files(path):
            short, long_entries = short_for(name)
            entries += long_entries
            entries += dir_entry(short, 0x20, first, size)

        if len(entries) > ROOT_SECTORS * SECTOR_SIZE:
            fail(f"directory too large: {path!r}")
        return bytes(entries)

    def build_fat(self) -> bytes:
        raw = bytearray(FAT_SECTORS * SECTOR_SIZE)
        for index, value in enumerate(self.fat):
            raw[index * 2:index * 2 + 2] = le16(value)
        return bytes(raw)

    def write(self, output: Path) -> None:
        boot = bytearray(SECTOR_SIZE)
        boot[0:3] = b"\xEB\x3C\x90"
        boot[3:11] = b"FALCONOS"
        boot[11:13] = le16(SECTOR_SIZE)
        boot[13] = SECTORS_PER_CLUSTER
        boot[14:16] = le16(RESERVED_SECTORS)
        boot[16] = NUM_FATS
        boot[17:19] = le16(ROOT_ENTRIES)
        boot[19:21] = le16(TOTAL_SECTORS)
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
        self.image[0:SECTOR_SIZE] = boot

        fat = self.build_fat()
        for copy in range(NUM_FATS):
            offset = (RESERVED_SECTORS + copy * FAT_SECTORS) * SECTOR_SIZE
            self.image[offset:offset + len(fat)] = fat

        root_offset = (RESERVED_SECTORS + NUM_FATS * FAT_SECTORS) * SECTOR_SIZE
        root = self.build_directory(())
        self.image[root_offset:root_offset + len(root)] = root

        for path, cluster in self.directories.items():
            if path:
                self.write_cluster(cluster, self.build_directory(path))

        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_bytes(self.image)


def main() -> int:
    if len(sys.argv) < 4 or (len(sys.argv) - 2) % 2 != 0:
        print(__doc__.strip())
        return 2

    output = Path(sys.argv[1])
    pairs = [
        (Path(sys.argv[index]), sys.argv[index + 1])
        for index in range(2, len(sys.argv), 2)
    ]

    image = FatImage()
    for host_path, fat_path in pairs:
        if not host_path.is_file():
            fail(f"host file not found: {host_path}")
        data = host_path.read_bytes()
        if not data:
            fail(f"empty file: {host_path}")
        parts = normalize(fat_path)
        for depth in range(1, len(parts)):
            parent = parts[:depth]
            if parent not in image.directories:
                if image.next_cluster > CLUSTER_COUNT:
                    fail("image is full")
                image.directories[parent] = image.next_cluster
                image.next_cluster += 1
                image.fat[image.directories[parent]] = 0xFFFF
        image.add_file(fat_path, host_path, data)

    image.write(output)
    total = sum(size for _, _, _, size in image.files)
    print(
        f"mkfat: {output} ({len(image.image)} bytes, FAT16, "
        f"{len(image.files)} files, {total} bytes)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
