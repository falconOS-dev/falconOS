#!/usr/bin/env python3
"""Live boot on a machine with no COM1 UART (like most laptops).

QEMU runs with `-serial none`, so port 0x3F8 is unbacked and reads 0xFF.
The test types a command with the emulated PS/2 keyboard and reads the
framebuffer text back by matching glyphs against kernel/font8x8.cpp.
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
from test_live import pick_port, qmp_cmd, read_json, type_text  # noqa: E402

LIVE_ISO = BUILD / "falcon-live.iso"
TIMEOUT_SECONDS = 180


def load_font() -> dict[bytes, str]:
    source = (ROOT / "kernel" / "font8x8.cpp").read_text(encoding="utf-8")
    rows = re.findall(r"\{((?:\s*0x[0-9A-Fa-f]{2}\s*,?){8})\}", source)
    glyphs: dict[bytes, str] = {}
    for code, row in enumerate(rows[:128]):
        bits = bytes(int(value, 16) for value in re.findall(r"0x([0-9A-Fa-f]{2})", row))
        if code < 0x20 or code == 0x7F:
            continue
        glyphs.setdefault(bits, chr(code))
    glyphs[bytes(8)] = " "
    return glyphs


def read_ppm(path: Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    fields: list[bytes] = []
    offset = 2
    while len(fields) < 3:
        while data[offset : offset + 1].isspace():
            offset += 1
        start = offset
        while not data[offset : offset + 1].isspace():
            offset += 1
        fields.append(data[start:offset])
    width, height, _ = (int(value) for value in fields)
    return width, height, data[offset + 1 :]


def screen_text(path: Path, glyphs: dict[bytes, str]) -> list[str]:
    width, height, pixels = read_ppm(path)
    scale = 3 if width >= 2400 else (2 if width >= 800 else 1)
    cell = 8 * scale
    lines: list[str] = []
    for row in range(height // cell):
        text = []
        for column in range(width // cell):
            bits = bytearray(8)
            for y in range(8):
                for x in range(8):
                    px = column * cell + x * scale
                    py = row * cell + y * scale
                    index = (py * width + px) * 3
                    if pixels[index] + pixels[index + 1] + pixels[index + 2] > 300:
                        bits[y] |= 1 << x
            text.append(glyphs.get(bytes(bits), "?"))
        lines.append("".join(text).rstrip())
    return lines


def main() -> int:
    if not LIVE_ISO.exists():
        print("error: falcon-live.iso missing; run make live", file=sys.stderr)
        return 1
    glyphs = load_font()
    qemu = find_qemu()
    code, vars_path = find_ovmf()
    firmware = BUILD / "ovmf-live-noserial.fd"
    firmware.write_bytes(load_firmware(code, vars_path))
    screenshot = BUILD / "live-noserial.ppm"
    if screenshot.exists():
        screenshot.unlink()

    qmp_port = pick_port()
    command = [
        qemu,
        "-machine", "q35",
        "-m", "512",
        "-smp", "4",
        "-drive", f"if=pflash,format=raw,file={firmware}",
        "-cdrom", str(LIVE_ISO),
        "-boot", "d",
        "-serial", "none",
        "-display", "none",
        "-no-reboot",
        "-monitor", "none",
        "-qmp", f"tcp:127.0.0.1:{qmp_port},server,nowait",
    ]
    print("test_live_noserial: " + " ".join(command))
    process = subprocess.Popen(
        command,
        cwd=ROOT,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )

    failures: list[str] = []
    lines: list[str] = []
    try:
        time.sleep(1.0)
        qmp = socket.create_connection(("127.0.0.1", qmp_port), timeout=10)
        qmp.settimeout(10)
        read_json(qmp)
        qmp_cmd(qmp, "qmp_capabilities")

        deadline = time.time() + TIMEOUT_SECONDS
        shell_up = False
        while time.time() < deadline:
            qmp_cmd(qmp, "screendump", {"filename": str(screenshot).replace("\\", "/")})
            time.sleep(0.3)
            if screenshot.exists():
                lines = screen_text(screenshot, glyphs)
                if any(line.startswith("falconOS$") for line in lines):
                    shell_up = True
                    break
            time.sleep(1.0)
        if not shell_up:
            failures.append("shell prompt never appeared on the framebuffer")
        else:
            # Let a broken console spin for a while before typing.
            time.sleep(3.0)
            type_text(qmp, "echo nouart\n")
            time.sleep(2.0)
            qmp_cmd(qmp, "screendump", {"filename": str(screenshot).replace("\\", "/")})
            time.sleep(0.5)
            lines = screen_text(screenshot, glyphs)
            if not any(line == "falconOS$ echo nouart" for line in lines):
                failures.append("typed command not echoed on screen")
            if not any(line == "nouart" for line in lines):
                failures.append("command output missing on screen")
            if any("command not found" in line for line in lines):
                failures.append("phantom input: 'command not found' on screen")
            if any("PANIC" in line for line in lines):
                failures.append("kernel panic on screen")
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)

    if failures:
        print("--- screen ---", file=sys.stderr)
        print("\n".join(line for line in lines if line), file=sys.stderr)
        for failure in failures:
            print(f"test_live_noserial: FAIL {failure}", file=sys.stderr)
        return 1
    print("test_live_noserial: PASS (no UART, PS/2 typing, no phantom input)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
