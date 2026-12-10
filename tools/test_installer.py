#!/usr/bin/env python3
"""Tests for M7b GPT + ESP scratch-image installer + installed-disk boot."""

from __future__ import annotations

import os
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from installer import (  # noqa: E402
    ESP_FIRST_LBA,
    ESP_TYPE_GUID,
    GPT_ENTRIES_LBA,
    GPT_ENTRY_COUNT,
    GPT_ENTRY_SIZE,
    GPT_HEADER_SIZE,
    SECTOR_SIZE,
    build_gpt_esp_image,
)
from test_iso import (  # noqa: E402
    BUILD,
    DnsResponder,
    TcpEchoServer,
    find_ovmf,
    find_qemu,
    load_firmware,
)

SERIAL = BUILD / "serial-m7b-installed.log"
QEMU_OUT = BUILD / "qemu-m7b-installed.out"
QEMU_ERR = BUILD / "qemu-m7b-installed.err"
TIMEOUT_SECONDS = 240


def unpack_gpt_header(image: bytes, lba: int) -> dict:
    start = lba * SECTOR_SIZE
    header = bytearray(image[start:start + SECTOR_SIZE])
    assert len(header) == SECTOR_SIZE
    fields = {
        "sig": bytes(header[0:8]),
        "revision": struct.unpack_from("<I", header, 8)[0],
        "header_size": struct.unpack_from("<I", header, 12)[0],
        "crc": struct.unpack_from("<I", header, 16)[0],
        "current": struct.unpack_from("<Q", header, 24)[0],
        "backup": struct.unpack_from("<Q", header, 32)[0],
        "first_usable": struct.unpack_from("<Q", header, 40)[0],
        "last_usable": struct.unpack_from("<Q", header, 48)[0],
        "disk_guid": bytes(header[56:72]),
        "entries_lba": struct.unpack_from("<Q", header, 72)[0],
        "entry_count": struct.unpack_from("<I", header, 80)[0],
        "entry_size": struct.unpack_from("<I", header, 84)[0],
        "entries_crc": struct.unpack_from("<I", header, 88)[0],
    }
    saved_crc = fields["crc"]
    struct.pack_into("<I", header, 16, 0)
    fields["crc_ok"] = zlib.crc32(header[:fields["header_size"]]) == saved_crc
    return fields


def check_format(output: Path) -> None:
    image = output.read_bytes()
    disk_sectors = len(image) // SECTOR_SIZE
    assert disk_sectors > ESP_FIRST_LBA + 8192

    mbr = image[:SECTOR_SIZE]
    assert mbr[510] == 0x55 and mbr[511] == 0xAA
    assert mbr[446 + 4] == 0xEE  # protective MBR
    assert struct.unpack_from("<I", mbr, 446 + 8)[0] == 1
    assert struct.unpack_from("<I", mbr, 446 + 12)[0] == disk_sectors - 1
    assert mbr[446 + 0] == 0  # not bootable; no real disk boot flag test

    primary = unpack_gpt_header(image, 1)
    backup = unpack_gpt_header(image, disk_sectors - 1)
    assert primary["sig"] == b"EFI PART"
    assert primary["revision"] == 0x00010000
    assert primary["header_size"] == GPT_HEADER_SIZE
    assert primary["crc_ok"], primary
    assert backup["crc_ok"], backup
    assert primary["current"] == 1
    assert primary["backup"] == disk_sectors - 1
    assert backup["current"] == disk_sectors - 1
    assert backup["backup"] == 1
    assert primary["entries_crc"] == backup["entries_crc"]
    assert primary["entry_count"] == GPT_ENTRY_COUNT == 128
    assert primary["entry_size"] == GPT_ENTRY_SIZE == 128
    assert primary["entries_lba"] == GPT_ENTRIES_LBA == 2
    assert backup["entries_lba"] == disk_sectors - 1 - GPT_ENTRY_COUNT * GPT_ENTRY_SIZE // SECTOR_SIZE
    assert primary["disk_guid"] == backup["disk_guid"]

    entries_len = GPT_ENTRY_COUNT * GPT_ENTRY_SIZE
    primary_entries = image[GPT_ENTRIES_LBA * SECTOR_SIZE:GPT_ENTRIES_LBA * SECTOR_SIZE + entries_len]
    backup_entries_start = backup["entries_lba"] * SECTOR_SIZE
    backup_entries = image[backup_entries_start:backup_entries_start + entries_len]
    assert primary_entries == backup_entries
    assert zlib.crc32(primary_entries) == primary["entries_crc"]

    entry = primary_entries[:GPT_ENTRY_SIZE]
    assert entry[0:16] == ESP_TYPE_GUID
    assert entry[16:32] != b"\x00" * 16
    first_lba, last_lba, attributes = struct.unpack_from("<QQQ", entry, 32)
    assert first_lba == ESP_FIRST_LBA
    assert last_lba > first_lba
    assert attributes == 0
    name_raw = entry[56:128]
    name_end = len(name_raw)
    for index in range(0, len(name_raw), 2):
        if name_raw[index:index + 2] == b"\x00\x00":
            name_end = index
            break
    name = name_raw[:name_end].decode("utf-16-le").rstrip("\x00")
    assert name == "falconOS ESP", name

    esp = image[ESP_FIRST_LBA * SECTOR_SIZE:(ESP_FIRST_LBA + 8192) * SECTOR_SIZE]
    assert esp[:3] == b"\xEB\x3C\x90"
    assert esp[510] == 0x55 and esp[511] == 0xAA
    assert esp[54:62] == b"FAT16   "
    # `mkfat.py` created BOOTX64 + FALCON paths; directory names are 8.3.
    root_offset = (1 + 2 * struct.unpack_from("<H", esp, 22)[0]) * SECTOR_SIZE
    root = esp[root_offset:root_offset + 32 * 512]
    assert b"EFI        " in root or b"EFI" in root
    assert b"FALCON  " in root or b"FALCON" in root
    # Bootloader + kernel exist in FAT. QEMU boot below verifies contents.


def wait_for_marker(marker: str, deadline: float, serial: Path) -> bool:
    while time.time() < deadline:
        if serial.exists():
            try:
                if marker in serial.read_text(errors="replace"):
                    return True
            except OSError:
                pass
        time.sleep(0.1)
    return False


def boot_installed_disk(output: Path) -> bool:
    qemu = find_qemu()
    code, vars_path = find_ovmf()
    firmware = BUILD / "ovmf-m7b.fd"
    firmware.write_bytes(load_firmware(code, vars_path))

    for path in (SERIAL, QEMU_OUT, QEMU_ERR):
        if path.exists():
            path.unlink()

    command = [
        qemu,
        "-machine", "q35",
        "-m", "512",
        "-smp", "1",
        "-drive", f"if=pflash,format=raw,file={firmware}",
        "-drive", f"if=none,id=m7disk,format=raw,file={output}",
        "-device", "ahci,id=m7ahci",
        "-device", "ide-hd,drive=m7disk,bus=m7ahci.0",
        "-boot", "c",
        "-netdev", "user,id=net0",
        "-device", "e1000,netdev=net0,mac=52:54:00:12:34:56,romfile=",
        "-serial", f"file:{SERIAL}",
        "-display", "none",
        "-no-reboot",
        "-monitor", "none",
    ]
    print("boot installed disk without CD:")
    print(" ".join(command))

    try:
        DnsResponder()
        TcpEchoServer()
    except OSError:
        # If peers are already running in this test process, fine; but don't
        # hide a genuinely failed bind unless markers prove boot.  We test up
        # to M3 only, which does not need peers, but keep peers best-effort.
        pass

    with open(QEMU_OUT, "wb") as out, open(QEMU_ERR, "wb") as err:
        process = subprocess.Popen(
            command,
            cwd=ROOT,
            stdout=out,
            stderr=err,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        deadline = time.time() + TIMEOUT_SECONDS
        try:
            # Full boot through M4 proves installed ESP contents + kernel.
            found = wait_for_marker("falconOS: M4 core OK", deadline, SERIAL)
            if not found:
                found_m3 = wait_for_marker("falconOS: M3 core OK", time.time() + 5, SERIAL)
                print("M3 fallback", found_m3, file=sys.stderr)
        finally:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill(); process.wait(timeout=5)

    serial_text = SERIAL.read_text(errors="replace") if SERIAL.exists() else ""
    required = [
        "falconOS: bootloader alive",
        "falconOS: M3 kernel entered",
        "falconOS: M3 core OK",
        "falconOS: M4 core OK",
    ]
    missing = [marker for marker in required if marker not in serial_text]
    if missing:
        print("missing markers:", missing, file=sys.stderr)
        print("--- serial tail ---", file=sys.stderr)
        print(serial_text[-8000:], file=sys.stderr)
        err_text = QEMU_ERR.read_text(errors="replace") if QEMU_ERR.exists() else ""
        if err_text:
            print("--- QEMU stderr ---", file=sys.stderr)
            print(err_text[-4000:], file=sys.stderr)
        return False
    return True


def main() -> int:
    BUILD.mkdir(parents=True, exist_ok=True)

    # Independent refusals
    scratch = BUILD / "m7b-refusal.img"
    esp_image = BUILD / "esp.img"
    if not esp_image.exists():
        raise SystemExit("error: E:\\falconOS-build\\esp.img missing; run make iso first")

    try:
        build_gpt_esp_image(scratch, esp_image, confirm_erase=False)
    except PermissionError:
        pass
    else:
        raise AssertionError("installer must require explicit erase confirmation")

    try:
        build_gpt_esp_image(Path(r"\\.\PhysicalDrive0"), esp_image, confirm_erase=True)
    except PermissionError:
        pass
    else:
        raise AssertionError("installer must refuse block-device namespace")

    output = BUILD / "m7b-installed.img"
    if output.exists():
        output.unlink()
    build_gpt_esp_image(output, esp_image, confirm_erase=True)
    check_format(output)

    if not boot_installed_disk(output):
        print("test_installer: FAIL", file=sys.stderr)
        return 1
    print("test_installer: PASS (GPT + ESP + CRC + scratch + boot-without-CD)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
