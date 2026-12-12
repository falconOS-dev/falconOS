#!/usr/bin/env python3
"""M9 stage 1: `lspci` and `wifi` shell commands.

QEMU has no RTL8852BE and this QEMU build cannot fake PCI IDs, so the real
chip's register reads can only be verified on real hardware.  This test
covers everything around that:

* `lspci` lists devices (the q35 host bridge and the VGA card appear)
* `wifi` with no RTL8852BE present says so instead of failing
* `wifi 00:00.0` on a device without a memory BAR2 stops cleanly
* `wifi <vga>` on the VGA card (which does have a memory BAR2) runs the real
  map-BAR2-and-read-registers path without a crash or panic
* `wifi 7f:1f.7` (nothing there) and a malformed address are rejected
"""

from __future__ import annotations

import re
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from test_iso import BUILD, find_ovmf, find_qemu, load_firmware  # noqa: E402
from test_live import (  # noqa: E402
    pick_port,
    qmp_cmd,
    read_json,
    wait_for_prompt_count,
    wait_for_text,
)

LIVE_ISO = BUILD / "falcon-live.iso"
TIMEOUT_SECONDS = 240


def press(qmp: socket.socket, keys: list[str]) -> None:
    qmp_cmd(qmp, "send-key", {
        "keys": [{"type": "qcode", "data": key} for key in keys],
        "hold-time": 50,
    })
    time.sleep(0.18)


def type_line(qmp: socket.socket, text: str) -> None:
    for char in text:
        if char == " ":
            press(qmp, ["spc"])
        elif char == ":":
            press(qmp, ["shift", "semicolon"])
        elif char == ".":
            press(qmp, ["dot"])
        else:
            press(qmp, [char.lower()])
    press(qmp, ["ret"])


def main() -> int:
    if not LIVE_ISO.exists():
        print("error: falcon-live.iso missing; run make live", file=sys.stderr)
        return 1
    qemu = find_qemu()
    code, vars_path = find_ovmf()
    firmware = BUILD / "ovmf-wifi.fd"
    firmware.write_bytes(load_firmware(code, vars_path))
    serial = BUILD / "serial-wifi.log"
    if serial.exists():
        serial.unlink()

    qmp_port = pick_port()
    command = [
        qemu,
        "-machine", "q35",
        "-m", "512",
        "-smp", "2",
        "-drive", f"if=pflash,format=raw,file={firmware}",
        "-cdrom", str(LIVE_ISO),
        "-boot", "d",
        "-serial", f"file:{serial}",
        "-display", "none",
        "-no-reboot",
        "-monitor", "none",
        "-qmp", f"tcp:127.0.0.1:{qmp_port},server,nowait",
    ]
    print("test_wifi: " + " ".join(command))
    process = subprocess.Popen(
        command,
        cwd=ROOT,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )

    failures: list[str] = []
    deadline = time.time() + TIMEOUT_SECONDS
    prompts = 1
    try:
        if not wait_for_text(serial, "falconOS$ ", deadline):
            print("test_wifi: FAIL shell prompt did not appear", file=sys.stderr)
            return 1
        qmp = socket.create_connection(("127.0.0.1", qmp_port), timeout=10)
        qmp.settimeout(10)
        read_json(qmp)
        qmp_cmd(qmp, "qmp_capabilities")

        def run(line: str) -> None:
            nonlocal prompts
            type_line(qmp, line)
            prompts += 1
            if not wait_for_prompt_count(serial, prompts, deadline):
                failures.append(f"prompt did not return after {line!r}")

        run("lspci")
        text = serial.read_text(errors="replace")
        match = re.search(r"([0-9a-f]{2}:[0-9a-f]{2}\.[0-7]) 1234:1111", text)
        if match is None:
            failures.append("lspci did not list the VGA card (1234:1111)")
            vga = "00:01.0"
        else:
            vga = match.group(1)

        run("wifi")
        run("wifi 00:00.0")
        run(f"wifi {vga}")
        run("wifi 7f:1f.7")
        run("wifi zzz")
        # No RTL8852BE here: power commands must refuse, not touch anything.
        run("wifi on")
        run("wifi off")
        run("wifi dma")
        run("wifi rings")
        run("wifi fw")
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)

    text = serial.read_text(errors="replace") if serial.exists() else ""
    required = [
        "PCI devices: ",
        "8086:29c0",
        "not found: no PCI device 10ec:b852 or 10ec:b85b",
        "network/wireless devices the machine does report:",
        "8086:10d3 0200",  # QEMU's default NIC, listed as a network device
        "using the device you named (ID not checked)",
        "BAR2 is not a usable memory BAR: stopping",
        "registers (read-only):",
        "SYS_CFG1",
        "no PCI device at that address",
        "usage: wifi [on|off|dma|rings|fw|bb:dd.f]",
        "RTL8852BE power on (stage 2)",
        "RTL8852BE power off (stage 2)",
        "RTL8852BE DMA pre-init (stage 3a)",
        "RTL8852BE descriptor rings (stage 3b)",
        "RTL8852BE firmware file (stage 4a, read-only)",
    ]
    for needle in required:
        if needle not in text:
            failures.append(f"missing in output: {needle!r}")
    if "--expect-fw" in sys.argv:
        # The live image carries the real firmware file: the whole path
        # (loader -> boot info -> kernel -> parser) must report it.  Values
        # come from an independent Python walk of the file.
        expected = [
            "firmware file: 1594394 bytes, checksum 0x181f92c7",
            "no readable RTL8852BE: checking the file as revision 2",
            "container: 5 images, file version 0.29.29.19",
            "selected image: type 5 (CE), revision 2, at 0x0e10c0, 327008 bytes",
            "firmware 0.29.29.19 commit 0xb65396df, built 2026-09-21 15:23",
            "header 144 bytes (64 dynamic), 3 sections, sent in 2020-byte packets",
            "section 0: type 2  chip address 0x18970000  311456 bytes, 155 packets",
            "section 1: type 1  chip address 0x18e12400  13360 bytes, 7 packets",
            "section 2: type 9 (security)  chip address 0x18e11920  2048 bytes, 2 packets",
            "total to download: 326864 bytes",
            "the firmware file is well formed; nothing was sent to the chip",
        ]
        for needle in expected:
            if needle not in text:
                failures.append(f"firmware report missing: {needle!r}")
    elif "no firmware file was loaded at boot" not in text:
        failures.append("expected the no-firmware message")
    if "KERNEL PANIC" in text:
        failures.append("kernel panic")

    if failures:
        print("--- serial tail ---", file=sys.stderr)
        print(text[-4000:], file=sys.stderr)
        for failure in failures:
            print(f"test_wifi: FAIL {failure}", file=sys.stderr)
        return 1
    print("test_wifi: PASS (lspci, wifi absent/manual/no-BAR/VGA-BAR2/bad address)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
