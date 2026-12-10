#!/usr/bin/env python3
"""falconOS GPT + ESP scratch-image installer.

Safety: creates/overwrites **regular scratch image files only**. Never opens
block devices. Requires explicit erase confirmation. Builds a GPT disk image
with one EFI System Partition populated from a prebuilt FAT16 ESP image
(normally produced by tools/mkfat.py with BOOTX64.EFI + FALCON/KERNEL.ELF).

This is a user-tested-on-spare-drive tool shape, but this checkpoint itself
has an automated QEMU *scratch image* test only; no real disk installation.
"""

from __future__ import annotations

import os
import stat
import struct
import uuid
import zlib
from pathlib import Path

SECTOR_SIZE = 512
PROTECTIVE_MBR_LBA = 0
GPT_HEADER_LBA = 1
GPT_ENTRIES_LBA = 2
GPT_ENTRY_COUNT = 128
GPT_ENTRY_SIZE = 128
GPT_ENTRY_SECTORS = GPT_ENTRY_COUNT * GPT_ENTRY_SIZE // SECTOR_SIZE
GPT_HEADER_SIZE = 92
ESP_FIRST_LBA = 2048

# EFI System Partition type GUID C12A7328-F81F-11D2-BA4B-00A0C93EC93B
ESP_TYPE_GUID = uuid.UUID("C12A7328-F81F-11D2-BA4B-00A0C93EC93B").bytes_le
DISK_GUID = uuid.UUID("f41c0d00-4d37-4d37-8000-000000000001").bytes_le
PARTITION_GUID = uuid.UUID("f41c0d00-4d37-4d37-8000-000000000002").bytes_le


def _name83_ok(data: bytes, offset: int, name: str, extension: str) -> bool:
    actual_name = data[offset:offset + 8].decode("ascii", errors="replace").rstrip()
    actual_ext = data[offset + 8:offset + 11].decode("ascii", errors="replace").rstrip()
    return actual_name == name and actual_ext == extension


def _reject_unsafe_output(output: Path, confirm_erase: bool) -> None:
    if not confirm_erase:
        raise PermissionError("explicit erase confirmation required (confirm_erase=True / --confirm-erase)")

    rendered = os.fspath(output)
    lowered = rendered.lower()
    if rendered.startswith(("\\\\.\\", "\\\\?\\")) or lowered.startswith(("/dev/", "\\\\")):
        raise PermissionError("block-device / device-namespace paths are refused; scratch image files only")
    if output.exists():
        mode = output.stat().st_mode
        if stat.S_ISBLK(mode) or stat.S_ISCHR(mode) or stat.S_ISFIFO(mode) or stat.S_ISSOCK(mode):
            raise PermissionError("block/device outputs are refused; scratch image files only")
        if output.is_dir():
            raise PermissionError("output is a directory; scratch image file required")
        if not output.is_file():
            raise PermissionError("output exists and is not a regular scratch file")
    if output.exists():
        if output.resolve() == output.parent.resolve():
            raise PermissionError("refusing filesystem root")
    # Avoid accidental raw disk suffixes used by QEMU; output must be an
    # image-like regular file. Existing regular files require confirm_erase,
    # which is already checked above.
    if output.suffix.lower() in {".vhd", ".vhdx", ".vmdk", ".qcow2", ".iso", ".efi"}:
        raise PermissionError(f"refusing disk/image format suffix {output.suffix!r}; use a raw .img scratch file")


def _gpt_header(*, current_lba: int, backup_lba: int,
                first_usable_lba: int, last_usable_lba: int,
                entries_lba: int, entries_crc32: int,
                disk_guid: bytes) -> bytes:
    header = bytearray(GPT_HEADER_SIZE)
    struct.pack_into("<8sIIII", header, 0, b"EFI PART", 0x00010000,
                     GPT_HEADER_SIZE, 0, 0)
    struct.pack_into("<QQQQ", header, 24, current_lba, backup_lba,
                     first_usable_lba, last_usable_lba)
    header[56:72] = disk_guid
    struct.pack_into("<QIII", header, 72, entries_lba, GPT_ENTRY_COUNT,
                     GPT_ENTRY_SIZE, entries_crc32)
    struct.pack_into("<I", header, 16, zlib.crc32(header[:GPT_HEADER_SIZE]))
    padded = bytearray(SECTOR_SIZE)
    padded[:GPT_HEADER_SIZE] = header
    return bytes(padded)


# (partition entries are built in build_gpt_esp_image)


def build_gpt_esp_image(output: Path, esp_image: Path,
                        confirm_erase: bool = False,
                        disk_size: int | None = None) -> None:
    _reject_unsafe_output(output, confirm_erase)

    esp = esp_image.read_bytes()
    if len(esp) == 0 or len(esp) % SECTOR_SIZE != 0:
        raise ValueError("ESP image must be non-empty and sector aligned")
    if len(esp) < 512 or esp[510] != 0x55 or esp[511] != 0xAA:
        raise ValueError("ESP image does not have a FAT boot sector signature")
    # FAT16 check (the build's mkfat emits FAT16); EFI accepts FAT12/16/32,
    # but this checkpoint checks the known build output.
    if esp[54:62].decode("ascii", errors="replace") != "FAT16   ":
        raise ValueError("ESP image is not the expected FAT16 image")

    esp_sectors = len(esp) // SECTOR_SIZE
    backup_entries_lba = 0  # patched after disk size
    esp_end_lba = ESP_FIRST_LBA + esp_sectors - 1

    minimum = (esp_end_lba + GPT_ENTRY_SECTORS + 2) * SECTOR_SIZE
    if disk_size is None:
        disk_size = max(16 * 1024 * 1024, (esp_end_lba + GPT_ENTRY_SECTORS + 34) * SECTOR_SIZE)
    if disk_size < minimum:
        raise ValueError(f"disk_size too small; need at least {minimum} bytes")
    if disk_size % SECTOR_SIZE != 0:
        raise ValueError("disk_size must be sector aligned")

    disk_sectors = disk_size // SECTOR_SIZE
    backup_header_lba = disk_sectors - 1
    backup_entries_lba = backup_header_lba - GPT_ENTRY_SECTORS
    first_usable_lba = GPT_ENTRIES_LBA + GPT_ENTRY_SECTORS
    last_usable_lba = backup_entries_lba - 1
    if esp_end_lba > last_usable_lba:
        raise ValueError("ESP partition does not fit")

    image = bytearray(disk_size)

    # Protective MBR
    mbr = bytearray(SECTOR_SIZE)
    mbr[446 + 4] = 0xEE  # GPT protective
    struct.pack_into("<I", mbr, 446 + 8, 1)
    struct.pack_into("<I", mbr, 446 + 12, min(disk_sectors - 1, 0xFFFFFFFF))
    mbr[510] = 0x55
    mbr[511] = 0xAA
    image[0:SECTOR_SIZE] = mbr

    # GPT partition entries (primary + backup)
    entries = bytearray(GPT_ENTRY_COUNT * GPT_ENTRY_SIZE)
    entry = bytearray(GPT_ENTRY_SIZE)
    entry[0:16] = ESP_TYPE_GUID
    entry[16:32] = PARTITION_GUID
    struct.pack_into("<QQQ", entry, 32, ESP_FIRST_LBA, esp_end_lba, 0)
    name = "falconOS ESP".encode("utf-16-le")
    entry[56:56 + len(name)] = name
    entries[0:GPT_ENTRY_SIZE] = entry
    entries_crc32 = zlib.crc32(entries)
    entries_bytes = bytes(entries)

    primary_header = _gpt_header(
        current_lba=GPT_HEADER_LBA,
        backup_lba=backup_header_lba,
        first_usable_lba=first_usable_lba,
        last_usable_lba=last_usable_lba,
        entries_lba=GPT_ENTRIES_LBA,
        entries_crc32=entries_crc32,
        disk_guid=DISK_GUID,
    )
    backup_header = _gpt_header(
        current_lba=backup_header_lba,
        backup_lba=GPT_HEADER_LBA,
        first_usable_lba=first_usable_lba,
        last_usable_lba=last_usable_lba,
        entries_lba=backup_entries_lba,
        entries_crc32=entries_crc32,
        disk_guid=DISK_GUID,
    )

    image[GPT_HEADER_LBA * SECTOR_SIZE:(GPT_HEADER_LBA + 1) * SECTOR_SIZE] = primary_header
    entries_start = GPT_ENTRIES_LBA * SECTOR_SIZE
    image[entries_start:entries_start + len(entries_bytes)] = entries_bytes
    backup_entries_start = backup_entries_lba * SECTOR_SIZE
    image[backup_entries_start:backup_entries_start + len(entries_bytes)] = entries_bytes
    image[backup_header_lba * SECTOR_SIZE:(backup_header_lba + 1) * SECTOR_SIZE] = backup_header

    esp_start = ESP_FIRST_LBA * SECTOR_SIZE
    image[esp_start:esp_start + len(esp)] = esp

    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(image)


def main() -> int:
    import argparse

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="scratch output image (.img); never a block device")
    parser.add_argument("esp_image", type=Path, help="FAT16 ESP image from tools/mkfat.py")
    parser.add_argument("--confirm-erase", action="store_true", required=True,
                        help="REQUIRED: explicitly permit erasing/creating this scratch image file")
    parser.add_argument("--disk-size", type=int, default=None)
    args = parser.parse_args()
    if args.output.suffix.lower() != ".img":
        raise SystemExit("output must be a raw .img scratch file")
    build_gpt_esp_image(args.output, args.esp_image, confirm_erase=args.confirm_erase,
                        disk_size=args.disk_size)
    print(f"installer: {args.output} GPT + ESP scratch image created")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
