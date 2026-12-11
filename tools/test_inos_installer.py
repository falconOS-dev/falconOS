#!/usr/bin/env python3
"""In-OS installer + FAT32 ESP + FalconFS persistence test.

Phase 1 boots the ISO with one explicitly marked QEMU scratch disk attached,
drives the shell to run the in-OS installer (typed confirmation, refusal path),
then mounts the new FalconFS partition and writes /persist/marker.

Phase 2 reboots the same image with NO CD and NO ISO, so OVMF must find and
execute \\EFI\\BOOT\\BOOTX64.EFI on the freshly formatted FAT32 ESP.  The shell
then remounts FalconFS and reads the marker written in phase 1, proving that
both the boot files and the data partition survive a reboot.
"""

from __future__ import annotations

import os
import socket
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from test_iso import (  # noqa: E402
    BUILD,
    DnsResponder,
    TcpEchoServer,
    find_ovmf,
    find_qemu,
    load_firmware,
)

ISO = BUILD / "falcon.iso"
SCRATCH = BUILD / "m7c-inos-installer-scratch.img"
SERIAL_LOG = BUILD / "serial-m7c-inos-installer.log"
SERIAL_REBOOT_LOG = BUILD / "serial-m7c-reboot.log"
QEMU_OUT = BUILD / "qemu-m7c.out"
QEMU_ERR = BUILD / "qemu-m7c.err"
SIZE = 256 * 1024 * 1024
MARKER = b"FALCON-M6-QEMU-SCRATCH-ONLY"
CONFIRM = "ERASE FALCONOS"
SHELL_PROMPT = "falconOS$"
PAYLOAD = "hello-m7-persist"
SECTOR = 512
ESP_TYPE_GUID = bytes(
    [0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11,
     0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B]
)
FALCONFS_TYPE_GUID = bytes(
    [0x00, 0x0D, 0x1C, 0xF4, 0x37, 0x4D, 0x37, 0x4D,
     0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03]
)


class SerialSession:
    def __init__(self, port: int, log_path: Path, log_tail: int = 12000):
        self.log_path = log_path
        self.log_tail = log_tail
        self.socket = self._connect(port)
        self.buffer = bytearray()

    @staticmethod
    def _connect(port: int) -> socket.socket:
        deadline = time.time() + 30
        while time.time() < deadline:
            try:
                return socket.create_connection(("127.0.0.1", port), timeout=5)
            except OSError:
                time.sleep(0.1)
        raise TimeoutError(f"cannot connect to serial port {port}")

    def _drain(self, timeout: float) -> None:
        self.socket.settimeout(0.1)
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                chunk = self.socket.recv(4096)
            except socket.timeout:
                continue
            if not chunk:
                return
            self.buffer.extend(chunk)
            with self.log_path.open("ab") as log:
                log.write(chunk)

    def expect(self, needle: str, timeout: float, start: int = 0) -> str:
        deadline = time.time() + timeout
        text = self.buffer[start:].decode("utf-8", errors="replace")
        while needle not in text:
            if time.time() >= deadline:
                tail = text[-self.log_tail:]
                raise TimeoutError(
                    f"timed out waiting for {needle!r}\n--- serial tail ---\n{tail}"
                )
            self._drain(min(0.2, max(0.01, deadline - time.time())))
            text = self.buffer[start:].decode("utf-8", errors="replace")
        return text

    def send(self, line: str) -> None:
        self.socket.sendall(line.encode() + b"\n")

    def run(self, line: str, needle: str, timeout: float,
            pre_timeout: float = 30) -> str:
        start = len(self.buffer)
        self.send(line)
        self.expect(needle, timeout, start)
        self.expect(SHELL_PROMPT, pre_timeout, start)
        return self.buffer[start:].decode("utf-8", errors="replace")

    def command_with_output(self, line: str, timeout: float = 30,
                            pre_timeout: float = 30) -> str:
        start = len(self.buffer)
        self.send(line)
        self.expect(SHELL_PROMPT, timeout + pre_timeout, start)
        return self.buffer[start:].decode("utf-8", errors="replace")

    def close(self) -> None:
        try:
            self.socket.close()
        except OSError:
            pass


def pick_port() -> int:
    probe = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    probe.bind(("127.0.0.1", 0))
    port = probe.getsockname()[1]
    probe.close()
    return port


def qemu_command(firmware: Path, port: int, disk: Path, *, with_iso: bool) -> list[str]:
    command = [
        find_qemu(),
        "-machine", "q35",
        "-m", "512",
        "-smp", "1",
        "-drive", f"if=pflash,format=raw,file={firmware}",
        "-device", "ahci,id=m7ahci",
        "-drive", f"if=none,id=m7disk,format=raw,file={disk}",
        "-device", "ide-hd,drive=m7disk,bus=m7ahci.0",
        "-netdev", "user,id=net0",
        "-device", "e1000,netdev=net0,mac=52:54:00:12:34:56,romfile=",
        "-serial", f"tcp:127.0.0.1:{port},server,nowait",
        "-display", "none",
        "-no-reboot",
        "-monitor", "none",
    ]
    if with_iso:
        command += ["-cdrom", str(ISO), "-boot", "d"]
    else:
        command += ["-boot", "c"]
    return command


def start_qemu(command: list[str]) -> subprocess.Popen:
    QEMU_OUT.parent.mkdir(parents=True, exist_ok=True)
    out = QEMU_OUT.open("ab")
    err = QEMU_ERR.open("ab")
    return subprocess.Popen(
        command,
        cwd=ROOT,
        stdout=out,
        stderr=err,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )


def stop_qemu(process: subprocess.Popen) -> None:
    process.terminate()
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(timeout=5)


def make_scratch() -> None:
    data = bytearray(SIZE)
    data[2 * SECTOR:2 * SECTOR + len(MARKER)] = MARKER
    SCRATCH.write_bytes(data)


def read_gpt_entries(image: bytes) -> list[bytes]:
    header = image[SECTOR:2 * SECTOR]
    assert header[0:8] == b"EFI PART", "GPT header signature missing"
    saved_crc = struct.unpack_from("<I", header, 16)[0]
    patched = bytearray(header)
    struct.pack_into("<I", patched, 16, 0)
    assert zlib.crc32(bytes(patched[:92])) == saved_crc, "GPT header CRC mismatch"
    entries_lba = struct.unpack_from("<Q", header, 72)[0]
    count = struct.unpack_from("<I", header, 80)[0]
    size = struct.unpack_from("<I", header, 84)[0]
    assert count == 128 and size == 128, (count, size)
    start = entries_lba * SECTOR
    raw = image[start:start + count * size]
    return [raw[i * size:(i + 1) * size] for i in range(count)]


def partition_range(entry: bytes) -> tuple[int, int]:
    first, last = struct.unpack_from("<QQ", entry, 32)
    return first, last


def check_fat32_esp(image: bytes) -> None:
    entries = read_gpt_entries(image)
    esp = next((entry for entry in entries if entry[0:16] == ESP_TYPE_GUID), None)
    assert esp is not None, "no ESP partition in GPT"
    first_lba, last_lba = partition_range(esp)
    boot = image[first_lba * SECTOR:(first_lba + 1) * SECTOR]
    assert boot[0:3] == b"\xEB\x58\x90", boot[0:3]
    assert boot[510] == 0x55 and boot[511] == 0xAA, "ESP boot signature"
    assert boot[82:90] == b"FAT32   ", boot[82:90]
    bytes_per_sector = struct.unpack_from("<H", boot, 11)[0]
    sectors_per_cluster = boot[13]
    reserved = struct.unpack_from("<H", boot, 14)[0]
    fats = boot[16]
    total = struct.unpack_from("<I", boot, 32)[0]
    fat_sectors = struct.unpack_from("<I", boot, 36)[0]
    hidden = struct.unpack_from("<I", boot, 28)[0]
    assert bytes_per_sector == SECTOR, bytes_per_sector
    assert sectors_per_cluster == 1, sectors_per_cluster
    assert reserved >= 32 and fats == 2, (reserved, fats)
    assert total == last_lba - first_lba + 1, (total, first_lba, last_lba)
    assert hidden == first_lba, (hidden, first_lba)
    assert fat_sectors > 0, fat_sectors
    clusters = (total - reserved - fats * fat_sectors) // sectors_per_cluster
    assert clusters >= 65525, f"FAT32 needs >=65525 clusters, got {clusters}"

    fat = image[(first_lba + reserved) * SECTOR:
                (first_lba + reserved + 1) * SECTOR]
    assert struct.unpack_from("<I", fat, 0)[0] & 0x0FFFFFF8 == 0x0FFFFFF8
    assert struct.unpack_from("<I", fat, 4)[0] & 0x0FFFFFFF == 0x0FFFFFFF

    data_start = first_lba + reserved + fats * fat_sectors
    root = image[data_start * SECTOR:(data_start + 1) * SECTOR]
    names = {root[i:i + 11] for i in range(0, SECTOR, 32)}
    assert b"EFI        " in names, names
    assert b"FALCON     " in names, names

    falconfs = next(
        (entry for entry in entries if entry[0:16] == FALCONFS_TYPE_GUID), None
    )
    assert falconfs is not None, "no FalconFS partition in GPT"
    fs_first, _ = partition_range(falconfs)
    assert struct.unpack_from("<I", image, fs_first * SECTOR)[0] == 0x31465346, (
        "FalconFS superblock magic missing"
    )


def run_phase_one() -> None:
    code, vars_path = find_ovmf()
    firmware = BUILD / "ovmf-m7c.fd"
    firmware.write_bytes(load_firmware(code, vars_path))
    port = pick_port()
    process = start_qemu(qemu_command(firmware, port, SCRATCH, with_iso=True))
    session = SerialSession(port, SERIAL_LOG)
    try:
        session.expect(SHELL_PROMPT, 240)
        session.run("install", "Required confirmation", 30)
        session.run("install 0 WRONG", "installer: FAILED", 30)
        session.run(
            f"install 0 {CONFIRM}",
            "falconOS: M7 inos installer OK",
            120,
        )
        session.run("fsmount 0", "fsmount: OK", 30)
        session.run("fsmkdir /persist", "fsmkdir: OK", 30)
        session.run(
            f"fswrite /persist/marker {PAYLOAD}",
            "fswrite: OK",
            30,
        )
        session.expect(SHELL_PROMPT, 30)
    finally:
        session.close()
        stop_qemu(process)


def run_phase_two() -> None:
    code, vars_path = find_ovmf()
    firmware = BUILD / "ovmf-m7c-reboot.fd"
    firmware.write_bytes(load_firmware(code, vars_path))
    port = pick_port()
    process = start_qemu(qemu_command(firmware, port, SCRATCH, with_iso=False))
    session = SerialSession(port, SERIAL_REBOOT_LOG)
    try:
        boot = session.expect(SHELL_PROMPT, 240)
        for marker in (
            "falconOS: bootloader alive",
            "falconOS: M3 kernel entered",
            "falconOS: M5 core OK",
        ):
            assert marker in boot, f"reboot missing {marker!r}"
        session.run("fsmount 0", "fsmount: OK", 30)
        cat = session.command_with_output("fscat /persist/marker", 30)
        assert PAYLOAD in cat, cat
        session.run("fsls /persist", "marker", 30)
    finally:
        session.close()
        stop_qemu(process)


def main() -> int:
    BUILD.mkdir(parents=True, exist_ok=True)
    if not ISO.exists():
        print("error: build/falcon.iso missing; run make iso", file=sys.stderr)
        return 1
    for path in (SERIAL_LOG, SERIAL_REBOOT_LOG, QEMU_OUT, QEMU_ERR):
        if path.exists():
            path.unlink()

    make_scratch()

    try:
        DnsResponder()
    except OSError:
        pass
    try:
        TcpEchoServer()
    except OSError:
        pass

    try:
        run_phase_one()
        check_fat32_esp(SCRATCH.read_bytes())
        run_phase_two()
    except (AssertionError, TimeoutError, OSError) as error:
        print(f"test_inos_installer: FAIL\n{error}", file=sys.stderr)
        for path in (SERIAL_LOG, SERIAL_REBOOT_LOG):
            if path.exists():
                text = path.read_text(errors="replace")
                print(f"--- {path.name} tail ---", file=sys.stderr)
                print(text[-6000:], file=sys.stderr)
        return 1

    print(
        "test_inos_installer: PASS (typed confirm + refusal, GPT, FAT32 ESP, "
        "FalconFS mount/write, reboot-from-disk, persistence read)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
