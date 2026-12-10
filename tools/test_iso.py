#!/usr/bin/env python3
"""Boot build/falcon.iso as a CD and as a USB disk under QEMU + OVMF.

Both cases must load /FALCON/KERNEL.ELF, exit boot services, enter the
kernel, build page tables, handle exceptions and the PIT, allocate physical
pages and heap blocks, and run cooperative kernel threads.  The USB case
exercises the hybrid MBR/ESP layout, not El Torito.
"""

from __future__ import annotations

import os
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("FALCON_BUILD", r"E:\falconOS-build"))
ISO = BUILD / "falcon.iso"
MARKERS = [
    b"falconOS: bootloader alive",
    b"falconOS: boot services exited, entering kernel",
    b"falconOS: M3 kernel entered",
    b"falconOS: M3 framebuffer OK",
    b"falconOS: M3 pmm OK",
    b"falconOS: M3 heap OK",
    b"falconOS: M3 interrupts OK",
    b"falconOS: M3b apic OK",
    b"falconOS: M3b lapic OK",
    b"falconOS: M3b ioapic OK",
    b"falconOS: M3b smp OK",
    b"falconOS: M3b lapic timer OK",
    b"falconOS: M3b core OK",
    b"falconOS: M3 scheduler OK (preemptive)",
    b"falconOS: M3 core OK",
]
TIMEOUT_SECONDS = 120
FLASH_SIZE = 4 * 1024 * 1024


def find_qemu() -> str:
    candidate = os.environ.get("QEMU")
    if candidate:
        return candidate
    for path in (
        r"E:\falconOS-tools\qemu\qemu-system-x86_64.exe",
        r"D:\qemu\qemu-system-x86_64.exe",
    ):
        if Path(path).exists():
            return path
    raise SystemExit("error: qemu-system-x86_64 not found")


def find_ovmf() -> tuple[Path, Path | None]:
    env = os.environ.get("OVMF")
    if env:
        path = Path(env)
        if not path.exists():
            raise SystemExit(f"error: OVMF file not found: {path}")
        if path.stat().st_size == FLASH_SIZE:
            return path, None
        vars_path = Path(
            os.environ.get(
                "OVMF_VARS",
                r"E:\falconOS-tools\qemu\share\edk2-i386-vars.fd",
            )
        )
        return path, vars_path

    candidates = [
        Path(r"E:\falconOS-tools\qemu\share\edk2-x86_64-code.fd"),
        Path(r"D:\qemu\share\edk2-x86_64-code.fd"),
        Path(r"C:\Program Files\qemu\share\edk2-x86_64-code.fd"),
    ]
    for path in candidates:
        if path.exists():
            vars_path = path.with_name("edk2-i386-vars.fd")
            if vars_path.exists():
                return path, vars_path
            return path, None
    raise SystemExit("error: OVMF code image not found; set OVMF=...")


def load_firmware(code: Path, vars_path: Path | None) -> bytes:
    if vars_path is None and code.stat().st_size == FLASH_SIZE:
        return code.read_bytes()

    data = b""
    if vars_path is not None:
        data += vars_path.read_bytes()
    data += code.read_bytes()
    if len(data) != FLASH_SIZE:
        raise SystemExit(
            f"error: OVMF firmware is {len(data)} bytes, expected 4 MiB; "
            "set OVMF to a unified image or provide OVMF_VARS"
        )
    return data


def run_case(
    name: str,
    qemu: str,
    firmware_data: bytes,
    platform_args: list[str],
) -> tuple[list[str], str, str]:
    firmware = BUILD / f"ovmf-{name}.fd"
    firmware.write_bytes(firmware_data)
    serial = BUILD / f"serial-{name}.log"
    qemu_out = BUILD / f"qemu-{name}.out"
    qemu_err = BUILD / f"qemu-{name}.err"
    if serial.exists():
        serial.unlink()

    command = [
        qemu,
        "-machine", "q35",
        "-m", "512",
        "-smp", "4",
        "-drive", f"if=pflash,format=raw,file={firmware}",
        *platform_args,
        "-nic", "none",
        "-serial", f"file:{serial}",
        "-display", "none",
        "-no-reboot",
        "-monitor", "none",
    ]

    print(f"test_iso[{name}]: " + " ".join(command))
    with open(qemu_out, "wb") as out, open(qemu_err, "wb") as err:
        process = subprocess.Popen(
            command,
            cwd=ROOT,
            stdout=out,
            stderr=err,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )

        deadline = time.time() + TIMEOUT_SECONDS
        found = False
        while time.time() < deadline:
            if process.poll() is not None:
                break
            if serial.exists():
                try:
                    data = serial.read_bytes()
                    if all(marker in data for marker in MARKERS):
                        found = True
                        break
                except OSError:
                    pass
            time.sleep(0.2)

        if not found and serial.exists():
            try:
                data = serial.read_bytes()
                found = all(marker in data for marker in MARKERS)
            except OSError:
                pass

        if found:
            for _ in range(20):
                if process.poll() is not None:
                    break
                time.sleep(0.1)
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)

    serial_text = serial.read_text(errors="replace") if serial.exists() else ""
    error_text = ""
    if qemu_err.exists() and qemu_err.stat().st_size:
        error_text = qemu_err.read_text(errors="replace")
    missing = [marker.decode() for marker in MARKERS
               if marker.decode() not in serial_text]
    return missing, serial_text, error_text


def main() -> int:
    BUILD.mkdir(parents=True, exist_ok=True)
    if not ISO.exists():
        print("error: build/falcon.iso missing; run make iso", file=sys.stderr)
        return 1

    qemu = find_qemu()
    code, vars_path = find_ovmf()
    firmware_data = load_firmware(code, vars_path)

    cases = [
        (
            "cdrom",
            ["-cdrom", str(ISO), "-boot", "d"],
        ),
        (
            "usb",
            [
                "-device", "qemu-xhci",
                "-device", "usb-storage,drive=usbdisk",
                "-drive", f"id=usbdisk,file={ISO},format=raw,if=none",
                "-boot", "c",
            ],
        ),
    ]

    failures = 0
    for name, args in cases:
        missing, serial_text, error_text = run_case(
            name, qemu, firmware_data, args
        )
        print(f"--- serial [{name}] ---")
        print(serial_text, end="" if serial_text.endswith("\n") else "\n")
        if error_text:
            print(f"--- qemu stderr [{name}] ---")
            print(error_text, end="" if error_text.endswith("\n") else "\n")
        if not missing:
            print(f"test_iso[{name}]: PASS")
        else:
            print(
                f"test_iso[{name}]: FAIL (missing markers: "
                + ", ".join(missing) + ")",
                file=sys.stderr,
            )
            failures += 1

    if failures:
        print("test_iso: FAIL", file=sys.stderr)
        return 1
    print("test_iso: PASS (CD and USB)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
