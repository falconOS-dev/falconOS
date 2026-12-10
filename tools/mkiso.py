#!/usr/bin/env python3
"""Create a minimal UEFI-bootable ISO9660 image.

The ISO contains one El Torito EFI boot image (the FAT16 ESP produced by
mkfat.py).  UEFI firmware mounts that FAT image and loads
/EFI/BOOT/BOOTX64.EFI from it.

Usage: mkiso.py <output.iso> <esp.img>
"""

from __future__ import annotations

import struct
import sys
from pathlib import Path

SECTOR = 2048
SYSTEM_AREA_SECTORS = 16
PVD_LBA = 16
BOOT_RECORD_LBA = 17
TERMINATOR_LBA = 18
L_PATH_TABLE_LBA = 19
M_PATH_TABLE_LBA = 20
ROOT_DIR_LBA = 21
BOOT_CATALOG_LBA = 22
BOOT_IMAGE_LBA = 23

DEFAULT_DATE = bytes([126, 1, 1, 0, 0, 0, 0])  # 2026-01-01 00:00:00 UTC


def le16(value: int) -> bytes:
    return struct.pack("<H", value & 0xFFFF)


def be16(value: int) -> bytes:
    return struct.pack(">H", value & 0xFFFF)


def le32(value: int) -> bytes:
    return struct.pack("<I", value & 0xFFFFFFFF)


def be32(value: int) -> bytes:
    return struct.pack(">I", value & 0xFFFFFFFF)


def both16(value: int) -> bytes:
    return le16(value) + be16(value)


def both32(value: int) -> bytes:
    return le32(value) + be32(value)


def dir_record(
    name: bytes, extent: int, size: int, is_directory: bool = False
) -> bytes:
    record_length = 33 + len(name)
    if record_length % 2 != 0:
        record_length += 1

    record = bytearray(record_length)
    record[0] = record_length
    record[1] = 0
    record[2:10] = both32(extent)
    record[10:18] = both32(size)
    record[18:25] = DEFAULT_DATE
    record[25] = 0x02 if is_directory else 0x00
    record[26] = 0
    record[27] = 0
    record[28:32] = both16(1)
    record[32] = len(name)
    record[33:33 + len(name)] = name
    return bytes(record)


def path_table(extent: int, big_endian: bool) -> bytes:
    table = bytearray(10)
    table[0] = 1
    table[1] = 0
    table[2:6] = be32(extent) if big_endian else le32(extent)
    table[6:8] = be16(1) if big_endian else le16(1)
    table[8] = 0
    table[9] = 0
    return bytes(table)


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__.strip())
        return 2

    output = Path(sys.argv[1])
    boot_image = Path(sys.argv[2]).read_bytes()
    if not boot_image:
        print("error: empty boot image", file=sys.stderr)
        return 1
    if len(boot_image) % SECTOR != 0:
        print("error: boot image size must be a multiple of 2048", file=sys.stderr)
        return 1

    boot_image_sectors = len(boot_image) // SECTOR
    total_sectors = BOOT_IMAGE_LBA + boot_image_sectors
    boot_image_virtual_sectors = len(boot_image) // 512
    if boot_image_virtual_sectors > 0xFFFF:
        print("error: boot image too large for El Torito", file=sys.stderr)
        return 1

    root_record = dir_record(b"\x00", ROOT_DIR_LBA, SECTOR, True)

    pvd = bytearray(SECTOR)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[6] = 1
    pvd[7] = 0
    pvd[8:40] = b"FALCONOS".ljust(32, b" ")
    pvd[40:72] = b"FALCONOS".ljust(32, b" ")
    pvd[72:80] = b"\x00" * 8
    pvd[80:88] = both32(total_sectors)
    pvd[88:120] = b"\x00" * 32
    pvd[120:124] = both16(1)
    pvd[124:128] = both16(1)
    pvd[128:132] = both16(SECTOR)
    pvd[132:140] = both32(10)
    pvd[140:144] = le32(L_PATH_TABLE_LBA)
    pvd[144:148] = le32(0)
    pvd[148:152] = be32(M_PATH_TABLE_LBA)
    pvd[152:156] = be32(0)
    pvd[156:190] = root_record
    pvd[190:318] = b"FALCONOS".ljust(128, b" ")
    pvd[318:446] = b" " * 128
    pvd[446:574] = b"FALCONOS".ljust(128, b" ")
    pvd[574:702] = b"FALCONOS".ljust(128, b" ")
    pvd[702:739] = b" " * 37
    pvd[739:776] = b" " * 37
    pvd[776:813] = b" " * 37
    pvd[813:830] = b"2026010100000000\x00"
    pvd[830:847] = b"2026010100000000\x00"
    pvd[847:864] = b"0" * 16 + b"\x00"
    pvd[864:881] = b"0" * 16 + b"\x00"
    pvd[881] = 1
    pvd[882] = 0
    pvd[883:1395] = b"\x00" * 512
    pvd[1395:] = b"\x00" * (SECTOR - 1395)

    boot_record = bytearray(SECTOR)
    boot_record[0] = 0
    boot_record[1:6] = b"CD001"
    boot_record[6] = 1
    boot_record[7:39] = b"EL TORITO SPECIFICATION".ljust(32, b"\x00")
    boot_record[39:71] = b"\x00" * 32
    boot_record[71:75] = le32(BOOT_CATALOG_LBA)

    terminator = bytearray(SECTOR)
    terminator[0] = 255
    terminator[1:6] = b"CD001"
    terminator[6] = 1

    l_path = bytearray(SECTOR)
    l_path[0:10] = path_table(ROOT_DIR_LBA, False)
    m_path = bytearray(SECTOR)
    m_path[0:10] = path_table(ROOT_DIR_LBA, True)

    root_dir = bytearray(SECTOR)
    entries = [
        dir_record(b"\x00", ROOT_DIR_LBA, SECTOR, True),
        dir_record(b"\x01", ROOT_DIR_LBA, SECTOR, True),
        dir_record(b"EFIBOOT.IMG;1", BOOT_IMAGE_LBA, len(boot_image), False),
    ]
    offset = 0
    for entry in entries:
        root_dir[offset:offset + len(entry)] = entry
        offset += len(entry)

    # Hybrid MBR so the same image also boots as a USB disk.  The single
    # partition is the FAT ESP at the El Torito boot image location.  MBR
    # LBAs are in 512-byte units.
    mbr = bytearray(512)
    mbr[0:12] = b"\xFA\x31\xC0\x8E\xD0\xBC\x00\x7C\xFB\xF4\xEB\xFD"
    partition = 446
    mbr[partition + 0] = 0x00
    mbr[partition + 1:partition + 4] = b"\xFE\xFF\xFF"
    mbr[partition + 4] = 0xEF
    mbr[partition + 5:partition + 8] = b"\xFE\xFF\xFF"
    mbr[partition + 8:partition + 12] = le32(
        BOOT_IMAGE_LBA * (SECTOR // 512)
    )
    mbr[partition + 12:partition + 16] = le32(len(boot_image) // 512)
    mbr[510:512] = b"\x55\xAA"

    catalog = bytearray(SECTOR)
    catalog[0] = 0x01
    catalog[1] = 0xEF
    catalog[4:28] = b"FALCONOS".ljust(24, b"\x00")
    catalog[30] = 0x55
    catalog[31] = 0xAA
    checksum = sum(struct.unpack("<16H", bytes(catalog[0:32])))
    catalog[28:30] = le16(-checksum & 0xFFFF)

    entry = 32
    catalog[entry + 0] = 0x88
    catalog[entry + 1] = 0x00
    catalog[entry + 2:entry + 4] = le16(0)
    catalog[entry + 4] = 0
    catalog[entry + 5] = 0
    catalog[entry + 6:entry + 8] = le16(boot_image_virtual_sectors)
    catalog[entry + 8:entry + 12] = le32(BOOT_IMAGE_LBA)

    iso = bytearray(total_sectors * SECTOR)
    iso[0:512] = mbr
    iso[PVD_LBA * SECTOR:(PVD_LBA + 1) * SECTOR] = pvd
    iso[BOOT_RECORD_LBA * SECTOR:(BOOT_RECORD_LBA + 1) * SECTOR] = boot_record
    iso[TERMINATOR_LBA * SECTOR:(TERMINATOR_LBA + 1) * SECTOR] = terminator
    iso[L_PATH_TABLE_LBA * SECTOR:(L_PATH_TABLE_LBA + 1) * SECTOR] = l_path
    iso[M_PATH_TABLE_LBA * SECTOR:(M_PATH_TABLE_LBA + 1) * SECTOR] = m_path
    iso[ROOT_DIR_LBA * SECTOR:(ROOT_DIR_LBA + 1) * SECTOR] = root_dir
    iso[BOOT_CATALOG_LBA * SECTOR:(BOOT_CATALOG_LBA + 1) * SECTOR] = catalog
    iso[BOOT_IMAGE_LBA * SECTOR:] = boot_image

    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(iso)
    print(
        f"mkiso: {output} ({len(iso)} bytes, {total_sectors} sectors, "
        f"EFI boot image at LBA {BOOT_IMAGE_LBA})"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
