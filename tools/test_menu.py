#!/usr/bin/env python3
"""Boot menu + Windows chainload test.

QEMU boots build/falcon-live.iso with a second disk that carries a fake
\\EFI\\Microsoft\\Boot\\bootmgfw.efi (a tiny EFI program that prints a marker;
it is not Windows).  The loader must detect it, show a menu, and:

* arrows + Enter      -> start the fake Windows boot manager
* number key 2        -> start the fake Windows boot manager
* Enter on entry 1    -> boot the falconOS kernel
* no key              -> boot falconOS after the countdown

The fake Windows disk is hashed before and after: the menu is read-only.
"""

from __future__ import annotations

import hashlib
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from test_iso import BUILD, find_ovmf, find_qemu, load_firmware  # noqa: E402
from test_live import pick_port, qmp_cmd, read_json, wait_for_text  # noqa: E402

LIVE_ISO = BUILD / "falcon-live.iso"
WINDOWS_IMG = BUILD / "esp-fakewin.img"
TIMEOUT_SECONDS = 120

CASES = [
    # name, keys, expect windows, expect falconOS kernel
    ("arrows", ["down", "ret"], True, False),
    ("number", ["2"], True, False),
    ("enter-default", ["ret"], False, True),
    ("countdown", [], False, True),
]


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run_case(name: str, keys: list[str], want_windows: bool,
             want_kernel: bool, qemu: str, firmware_data: bytes) -> list[str]:
    serial = BUILD / f"serial-menu-{name}.log"
    if serial.exists():
        serial.unlink()
    firmware = BUILD / f"ovmf-menu-{name}.fd"
    firmware.write_bytes(firmware_data)
    # Work on a copy so the pristine image hash is a meaningful comparison.
    disk = BUILD / f"menu-{name}-windows.img"
    disk.write_bytes(WINDOWS_IMG.read_bytes())
    before = sha256(disk)

    qmp_port = pick_port()
    command = [
        qemu,
        "-machine", "q35",
        "-m", "512",
        "-smp", "2",
        "-drive", f"if=pflash,format=raw,file={firmware}",
        "-cdrom", str(LIVE_ISO),
        "-boot", "d",
        "-drive", f"if=none,id=winesp,format=raw,file={disk}",
        "-device", "virtio-blk-pci,drive=winesp",
        "-serial", f"file:{serial}",
        "-display", "none",
        "-no-reboot",
        "-monitor", "none",
        "-qmp", f"tcp:127.0.0.1:{qmp_port},server,nowait",
    ]
    print(f"test_menu[{name}]: " + " ".join(command))
    process = subprocess.Popen(
        command,
        cwd=ROOT,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )

    failures: list[str] = []
    deadline = time.time() + TIMEOUT_SECONDS
    try:
        if not wait_for_text(serial, "falconOS: boot menu", deadline):
            return ["boot menu never appeared"]
        qmp = socket.create_connection(("127.0.0.1", qmp_port), timeout=10)
        qmp.settimeout(10)
        read_json(qmp)
        qmp_cmd(qmp, "qmp_capabilities")
        for key in keys:
            time.sleep(0.6)
            qmp_cmd(qmp, "send-key", {
                "keys": [{"type": "qcode", "data": key}],
                "hold-time": 80,
            })

        marker = "FAKEWIN: bootmgfw.efi started" if want_windows else \
            "falconOS: M3 kernel entered"
        if not wait_for_text(serial, marker, deadline):
            failures.append(f"never saw {marker!r}")
        time.sleep(1.0)
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)

    text = serial.read_text(errors="replace") if serial.exists() else ""
    for needed in ("falconOS: menu entry: falconOS",
                   "falconOS: menu entry: Windows Boot Manager"):
        if needed not in text:
            failures.append(f"menu missing entry: {needed}")
    if want_windows:
        if "FAKEWIN: loaded with a device handle" not in text:
            failures.append("chainloaded image got no device handle")
        if "falconOS: M3 kernel entered" in text:
            failures.append("kernel started although Windows was chosen")
    if want_kernel:
        if "FAKEWIN: bootmgfw.efi started" in text:
            failures.append("Windows started although falconOS was chosen")
        if "falconOS: menu choice=0" not in text:
            failures.append("menu did not report choice=0")
    if sha256(disk) != before:
        failures.append("the Windows disk image was modified")

    if failures:
        print(f"--- serial tail [{name}] ---", file=sys.stderr)
        print(text[-3000:], file=sys.stderr)
    return failures


def main() -> int:
    for needed in (LIVE_ISO, WINDOWS_IMG):
        if not needed.exists():
            print(f"error: {needed} missing; run make test-menu", file=sys.stderr)
            return 1
    qemu = find_qemu()
    code, vars_path = find_ovmf()
    firmware_data = load_firmware(code, vars_path)

    failed = 0
    for name, keys, want_windows, want_kernel in CASES:
        failures = run_case(name, keys, want_windows, want_kernel, qemu,
                            firmware_data)
        if failures:
            failed += 1
            for failure in failures:
                print(f"test_menu[{name}]: FAIL {failure}", file=sys.stderr)
        else:
            print(f"test_menu[{name}]: PASS")

    if failed:
        print("test_menu: FAIL", file=sys.stderr)
        return 1
    print("test_menu: PASS (menu, Windows chainload, falconOS boot, countdown, read-only)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
