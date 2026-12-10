"""QEMU test for M6 xHCI keyboard/mouse HID reports.

Injects keyboard + mouse via QEMU QMP after the kernel prints its xHCI ready
marker.  No real disk writes; NVMe/AHCI scratch is not attached.  M4 network
peers are started on loopback because the kernel's M4 self-test needs them.
"""

from __future__ import annotations

import json
import os
import socket
import subprocess
import sys
import time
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
SERIAL = BUILD / "serial-xhci.log"
TIMEOUT_SECONDS = 240

READY = "falconOS: M6 xhci ready"
KEYBOARD = "falconOS: M6 xhci keyboard OK"
MOUSE = "falconOS: M6 xhci mouse OK"
CORE = "falconOS: M6 xhci OK"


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
            message = json.loads(line.decode("utf-8", errors="replace"))
            return message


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
        # QMP async events are skipped.


def wait_for(path: Path, needle: str, deadline: float) -> bool:
    while time.time() < deadline:
        if path.exists():
            try:
                if needle in path.read_text(errors="replace"):
                    return True
            except OSError:
                pass
        time.sleep(0.1)
    return False


def pick_port() -> int:
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    sock.close()
    return port


def main() -> int:
    BUILD.mkdir(parents=True, exist_ok=True)
    if SERIAL.exists():
        SERIAL.unlink()

    try:
        DnsResponder()
        TcpEchoServer()
    except OSError as exc:
        print(f"error: cannot start host network peers: {exc}", file=sys.stderr)
        return 1

    qemu = find_qemu()
    code, vars_path = find_ovmf()
    firmware_data = load_firmware(code, vars_path)
    firmware = BUILD / "ovmf-xhci.fd"
    firmware.write_bytes(firmware_data)

    qmp_port = pick_port()
    command = [
        qemu,
        "-machine", "q35",
        "-m", "512",
        "-smp", "1",
        "-drive", f"if=pflash,format=raw,file={firmware}",
        "-cdrom", str(ISO),
        "-boot", "d",
        "-device", "qemu-xhci,id=xhci",
        "-device", "usb-kbd,bus=xhci.0",
        "-device", "usb-mouse,bus=xhci.0",
        "-netdev", "user,id=net0",
        "-device", "e1000,netdev=net0,mac=52:54:00:12:34:56,romfile=",
        "-serial", f"file:{SERIAL}",
        "-display", "none",
        "-no-reboot",
        "-monitor", "none",
        "-qmp", f"tcp:127.0.0.1:{qmp_port},server,nowait",
    ]

    print(" ".join(command))
    process = subprocess.Popen(
        command,
        cwd=ROOT,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )

    deadline = time.time() + TIMEOUT_SECONDS
    try:
        if not wait_for(SERIAL, READY, deadline):
            print("FAIL: no xHCI ready marker", file=sys.stderr)
            print(SERIAL.read_text(errors="replace")[-6000:] if SERIAL.exists() else "")
            return 1

        qmp = socket.create_connection(("127.0.0.1", qmp_port), timeout=10)
        qmp.settimeout(10)
        read_json(qmp)  # greeting
        qmp_cmd(qmp, "qmp_capabilities")

        # Real keyboard injection: press + release 'a'.
        qmp_cmd(
            qmp,
            "send-key",
            {"keys": [{"type": "qcode", "data": "a"}]},
        )
        time.sleep(0.5)

        # Real relative mouse injection + button pulse.
        qmp_cmd(
            qmp,
            "input-send-event",
            {
                "events": [
                    {"type": "rel", "data": {"axis": "x", "value": 12}},
                    {"type": "rel", "data": {"axis": "y", "value": 8}},
                ]
            },
        )
        qmp_cmd(
            qmp,
            "input-send-event",
            {"events": [{"type": "btn", "data": {"button": "left", "down": True}}]},
        )
        time.sleep(0.2)
        qmp_cmd(
            qmp,
            "input-send-event",
            {"events": [{"type": "btn", "data": {"button": "left", "down": False}}]},
        )

        found = wait_for(SERIAL, CORE, deadline)
        serial_text = SERIAL.read_text(errors="replace") if SERIAL.exists() else ""
        keyboard = KEYBOARD in serial_text
        mouse = MOUSE in serial_text

        # Print relevant serial excerpt.
        for line in serial_text.splitlines():
            if "xhci" in line or "M6 xhci" in line or "M6 FAIL" in line:
                print(line)

        if found and keyboard and mouse:
            print("test_xhci: PASS (keyboard + mouse HID reports)")
            return 0

        print("test_xhci: FAIL", file=sys.stderr)
        print("keyboard", keyboard, "mouse", mouse, "core", found, file=sys.stderr)
        print("--- serial tail ---", file=sys.stderr)
        print(serial_text[-8000:], file=sys.stderr)
        return 1
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)


if __name__ == "__main__":
    raise SystemExit(main())
