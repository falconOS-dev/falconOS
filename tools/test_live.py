#!/usr/bin/env python3
"""M8c live-mode test.

Two QEMU cases:

* USB live boot: boot build/falcon-live.iso through usb-storage, use an xHCI
  USB keyboard, and attach unmarked NVMe/SATA disks.
* PS/2 live boot: boot the same image as a CD with no USB keyboard, use the
  emulated i8042 keyboard.

Both cases type a shell command, verify the framebuffer has visible text, and
prove the unmarked disks were not modified.
"""

from __future__ import annotations

import hashlib
import json
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from test_iso import (  # noqa: E402
    BUILD,
    find_ovmf,
    find_qemu,
    load_firmware,
)

LIVE_ISO = BUILD / "falcon-live.iso"
TIMEOUT_SECONDS = 240

BASE_MARKERS = [
    "falconOS: live boot flag set",
    "falconOS: M3 framebuffer OK",
    "falconOS: M8c console ready",
    "falconOS: M8c keyboard init",
    "falconOS: live mode: network, write tests, and TLS skipped",
    "falconOS: M6 live storage read-only",
    "falconOS: M8c live console ready",
    "falconOS: M5 core OK",
    "falconOS shell. Type 'help'.",
    "falconOS$ ",
]

FORBIDDEN = [
    "falconOS: M4 e1000 OK",
    "falconOS: M4 dhcp OK",
    "falconOS: M4 core OK",
    "falconOS: M7 mkfs OK",
    "falconOS: M7 core OK",
    "falconOS: M8 tls OK",
    "falconOS: M8 core OK",
    "falconOS: KERNEL PANIC",
]


def read_json(sock: socket.socket) -> dict:
    data = bytearray()
    while True:
        chunk = sock.recv(4096)
        if not chunk:
            raise OSError("QMP socket closed")
        data.extend(chunk)
        while b"\n" in data:
            line, _, rest = bytes(data).partition(b"\n")
            data = bytearray(rest)
            if not line.strip():
                continue
            return json.loads(line.decode("utf-8", errors="replace"))


def qmp_cmd(sock: socket.socket, command: str, arguments: dict | None = None) -> dict:
    payload: dict = {"execute": command}
    if arguments:
        payload["arguments"] = arguments
    sock.sendall(json.dumps(payload).encode() + b"\n")
    while True:
        message = read_json(sock)
        if "return" in message:
            return message
        if "error" in message:
            raise RuntimeError(message["error"])


def wait_for_text(path: Path, needle: str, deadline: float) -> bool:
    while time.time() < deadline:
        if path.exists():
            try:
                if needle in path.read_text(errors="replace"):
                    return True
            except OSError:
                pass
        time.sleep(0.1)
    return False


def prompt_count(path: Path) -> int:
    if not path.exists():
        return 0
    try:
        return path.read_text(errors="replace").count("falconOS$ ")
    except OSError:
        return 0


def wait_for_prompt_count(path: Path, count: int, deadline: float) -> bool:
    while time.time() < deadline:
        if prompt_count(path) >= count:
            return True
        time.sleep(0.1)
    return False


def pick_port() -> int:
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    sock.close()
    return port


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def make_unmarked(path: Path, seed: int) -> None:
    data = bytearray(1024 * 1024)
    value = seed
    for index in range(len(data)):
        value = (value * 1103515245 + 12345) & 0xFFFFFFFF
        data[index] = (value >> 16) & 0xFF
    path.write_bytes(bytes(data))


QCODES = {
    " ": "spc",
    "\n": "ret",
}


def type_text(qmp: socket.socket, text: str) -> None:
    for char in text:
        code = QCODES.get(char, char.lower())
        qmp_cmd(
            qmp,
            "send-key",
            {
                "keys": [{"type": "qcode", "data": code}],
                "hold-time": 50,
            },
        )
        time.sleep(0.18)


def check_screen(path: Path) -> tuple[bool, str]:
    if not path.exists():
        return False, "screendump missing"
    data = path.read_bytes()
    if not data.startswith(b"P6"):
        return False, "screendump is not a P6 PPM"
    offset = 2
    fields: list[bytes] = []
    while len(fields) < 3 and offset < len(data):
        while offset < len(data) and data[offset : offset + 1].isspace():
            offset += 1
        if offset < len(data) and data[offset : offset + 1] == b"#":
            while offset < len(data) and data[offset : offset + 1] != b"\n":
                offset += 1
            continue
        start = offset
        while offset < len(data) and not data[offset : offset + 1].isspace():
            offset += 1
        fields.append(data[start:offset])
    if len(fields) != 3:
        return False, "screendump header truncated"
    try:
        width, height, maximum = (int(value) for value in fields)
    except ValueError:
        return False, "screendump header invalid"
    offset += 1
    pixels = data[offset:]
    if maximum != 255 or len(pixels) < width * height * 3:
        return False, "screendump pixel data invalid"
    non_black = 0
    for index in range(0, width * height * 3, 3):
        if pixels[index] > 8 or pixels[index + 1] > 8 or pixels[index + 2] > 8:
            non_black += 1
    if non_black < 1000:
        return False, f"framebuffer appears blank ({non_black} lit pixels)"
    return True, f"{non_black} lit pixels"


def run_case(
    name: str,
    qemu: str,
    firmware: Path,
    platform_args: list[str],
    typed_text: str,
    expected_output: str,
    expected_key_source: str,
    attach_disks: bool,
) -> list[str]:
    serial = BUILD / f"serial-live-{name}.log"
    screenshot = BUILD / f"serial-live-{name}.ppm"
    for path in (serial, screenshot):
        if path.exists():
            path.unlink()

    nvme = BUILD / f"live-{name}-unmarked-nvme.img"
    sata = BUILD / f"live-{name}-unmarked-sata.img"
    make_unmarked(nvme, 0x12345678)
    make_unmarked(sata, 0x87654321)
    before_nvme = sha256(nvme)
    before_sata = sha256(sata)

    disk_args: list[str] = []
    if attach_disks:
        disk_args = [
            "-drive", f"if=none,id=liveNVMe,format=raw,file={nvme}",
            "-device", "nvme,drive=liveNVMe,serial=falcon-live-unmarked",
            "-device", "ahci,id=liveAhci",
            "-drive", f"if=none,id=liveSata,format=raw,file={sata}",
            "-device", "ide-hd,drive=liveSata,bus=liveAhci.0",
        ]

    qmp_port = pick_port()
    command = [
        qemu,
        "-machine", "q35",
        "-m", "512",
        "-smp", "4",
        "-drive", f"if=pflash,format=raw,file={firmware}",
        *platform_args,
        *disk_args,
        "-serial", f"file:{serial}",
        "-display", "none",
        "-no-reboot",
        "-monitor", "none",
        "-qmp", f"tcp:127.0.0.1:{qmp_port},server,nowait",
    ]

    print(f"test_live[{name}]: " + " ".join(command))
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
        if not wait_for_text(serial, "falconOS$ ", deadline):
            failures.append("shell prompt did not appear")
            return failures

        qmp = socket.create_connection(("127.0.0.1", qmp_port), timeout=10)
        qmp.settimeout(10)
        read_json(qmp)
        qmp_cmd(qmp, "qmp_capabilities")
        type_text(qmp, typed_text)

        if not wait_for_text(serial, expected_output, deadline):
            failures.append(f"input did not reach the shell ({expected_output!r})")
        if not wait_for_prompt_count(serial, 2, deadline):
            failures.append("shell prompt did not return after input")

        try:
            qmp_cmd(qmp, "screendump", {"filename": str(screenshot).replace("\\", "/")})
            time.sleep(0.5)
            okay, detail = check_screen(screenshot)
            if not okay:
                failures.append(f"framebuffer check failed: {detail}")
            else:
                print(f"test_live[{name}] framebuffer: {detail}")
        except Exception as exc:  # noqa: BLE001
            failures.append(f"screendump failed: {exc}")
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)

    serial_text = serial.read_text(errors="replace") if serial.exists() else ""
    for marker in BASE_MARKERS:
        if marker not in serial_text:
            failures.append(f"missing marker: {marker}")
    if expected_key_source not in serial_text:
        failures.append(f"missing key-source marker: {expected_key_source}")
    if name == "usb":
        # Even an explicitly confirmed install attempt must be refused in
        # live mode; the disk hash checks prove nothing was written.
        if "installer: refused; live mode never installs" not in serial_text:
            failures.append("install attempt was not refused in live mode")
    for marker in FORBIDDEN:
        if marker in serial_text:
            failures.append(f"unexpected marker in live mode: {marker}")

    if attach_disks:
        if before_nvme != sha256(nvme):
            failures.append("unmarked NVMe disk changed")
        if before_sata != sha256(sata):
            failures.append("unmarked SATA disk changed")

    if failures:
        print(f"--- serial tail [{name}] ---", file=sys.stderr)
        print(serial_text[-12000:], file=sys.stderr)
    return failures


def main() -> int:
    BUILD.mkdir(parents=True, exist_ok=True)
    if not LIVE_ISO.exists():
        print("error: build/falcon-live.iso missing; run make live", file=sys.stderr)
        return 1

    qemu = find_qemu()
    code, vars_path = find_ovmf()
    firmware_data = load_firmware(code, vars_path)

    cases = [
        (
            "usb",
            [
                "-device", "qemu-xhci,id=xhci",
                "-device", "usb-kbd,bus=xhci.0",
                "-device", "usb-storage,drive=usbdisk",
                "-drive", f"id=usbdisk,file={LIVE_ISO},format=raw,if=none",
                "-boot", "c",
            ],
            "echo livekey\ninstall 0 ERASE FALCONOS\n",
            "livekey\n",
            "falconOS: M8c xhci key=",
            True,
        ),
        (
            "ps2",
            ["-cdrom", str(LIVE_ISO), "-boot", "d"],
            "echo ps2key\n",
            "ps2key\n",
            "falconOS: M8c ps2 key=",
            False,
        ),
    ]

    failures = 0
    for name, args, typed, output, key_source, attach in cases:
        # OVMF writes boot variables back into pflash; give every case a fresh
        # copy so boot order cannot leak from the previous run.
        firmware = BUILD / f"ovmf-live-{name}.fd"
        firmware.write_bytes(firmware_data)
        case_failures = run_case(
            name, qemu, firmware, args, typed, output, key_source, attach
        )
        if case_failures:
            failures += 1
            for failure in case_failures:
                print(f"test_live[{name}]: FAIL {failure}", file=sys.stderr)
        else:
            print(f"test_live[{name}]: PASS")

    if failures:
        print("test_live: FAIL", file=sys.stderr)
        return 1
    print("test_live: PASS (USB + PS/2 live boot, no disk writes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
