#!/usr/bin/env python3
"""Boot build/falcon.iso as a CD and as a USB disk under QEMU + OVMF.

Both cases must load /FALCON/KERNEL.ELF, exit boot services, enter the
kernel, build page tables, handle exceptions, bring up the APIC/SMP core,
run preemptive kernel threads, enumerate PCIe, drive the e1000 NIC, acquire
a DHCP lease, resolve ARP and ICMP, answer a DNS query, and complete a TCP
echo.  The USB case exercises the hybrid MBR/ESP layout, not El Torito.
"""

from __future__ import annotations

import os
import socket
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("FALCON_BUILD", r"E:\falconOS-build"))
ISO = BUILD / "falcon.iso"
sys.path.insert(0, str(Path(__file__).resolve().parent))
from tls_test_server import TlsPackageServer  # noqa: E402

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
    b"falconOS: M4 pcie OK",
    b"falconOS: M4 e1000 OK",
    b"falconOS: M4 dhcp OK",
    b"falconOS: M4 arp OK",
    b"falconOS: M4 icmp OK",
    b"falconOS: M4 dns OK",
    b"falconOS: M4 tcp OK",
    b"falconOS: M4 core OK",
    b"falconOS: M5 ring3 OK",
    b"falconOS: M5 syscalls OK",
    b"falconOS: M5 libc OK",
    b"falconOS: M5 threads OK",
    b"falconOS: M5 shell OK",
    b"falconOS: M5 sockets OK",
    b"falconOS: M5 poll OK",
    b"falconOS: M5 core OK",
    b"falconOS: M6 block OK",
    b"falconOS: M6 nvme OK",
    b"falconOS: M6 ahci OK",
    b"falconOS: M6 storage OK",
    b"falconOS: M7 mkfs OK",
    b"falconOS: M7 vfs OK",
    b"falconOS: M7 falconfs OK",
    b"falconOS: M7 crashsafe OK",
    b"falconOS: M7 core OK",
    b"falconOS: M8 tls OK",
    b"falconOS: M8 package OK",
    b"falconOS: M8 core OK",
]
TIMEOUT_SECONDS = 240
FLASH_SIZE = 4 * 1024 * 1024


class DnsResponder:
    """Answers every A query with a fixed address.

    QEMU's slirp translates guest traffic for 10.0.2.2 (the virtual gateway)
    to the host loopback, so the guest resolves ``falcon.test`` without any
    dependency on the host's real DNS configuration.
    """

    def __init__(self, address: str = "10.0.2.42") -> None:
        self.address = address
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("127.0.0.1", 53))
        threading.Thread(target=self._loop, daemon=True).start()

    def _loop(self) -> None:
        while True:
            try:
                data, peer = self.sock.recvfrom(2048)
            except OSError:
                return
            try:
                self.sock.sendto(self._answer(data), peer)
            except OSError:
                pass

    def _answer(self, data: bytes) -> bytes:
        if len(data) < 12:
            return b""
        offset = 12
        while offset < len(data):
            size = data[offset]
            if size & 0xC0:
                offset += 2
                break
            offset += 1 + size
            if size == 0:
                break
        # The question section continues with QTYPE and QCLASS.
        offset = min(offset + 4, len(data))
        question = data[12:offset]
        header = bytearray(data[:12])
        header[2] = 0x81  # QR + RD
        header[3] = 0x80  # RA, RCODE 0
        header[6:8] = struct.pack("!H", 1)  # one answer
        header[8:12] = b"\x00\x00\x00\x00"
        answer = (
            b"\xc0\x0c"  # pointer to the question name
            + struct.pack("!HHIH", 1, 1, 60, 4)
            + socket.inet_aton(self.address)
        )
        return bytes(header) + question + answer


class TcpEchoServer:
    """Echoes bytes for the guest's TCP test on host loopback port 7."""

    def __init__(self) -> None:
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", 7))
        self.sock.listen(4)
        threading.Thread(target=self._loop, daemon=True).start()

    def _loop(self) -> None:
        while True:
            try:
                connection, _ = self.sock.accept()
            except OSError:
                return
            threading.Thread(
                target=self._handle, args=(connection,), daemon=True
            ).start()

    @staticmethod
    def _handle(connection: socket.socket) -> None:
        try:
            connection.settimeout(10)
            while True:
                data = connection.recv(4096)
                if not data:
                    break
                connection.sendall(data)
        except OSError:
            pass
        finally:
            connection.close()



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


M6_SCRATCH_MAGIC = b"FALCON-M6-QEMU-SCRATCH-ONLY"
M6_SCRATCH_MARKER_LBA = 2


def make_m6_scratch(size: int) -> bytes:
    """A QEMU scratch image explicitly authorized for reversible testing."""
    data = bytearray(size)
    offset = M6_SCRATCH_MARKER_LBA * 512
    data[offset : offset + len(M6_SCRATCH_MAGIC)] = M6_SCRATCH_MAGIC
    return bytes(data)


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

    # M6 scratch NVMe image.  QEMU scratch file only; never a real disk.
    m6_nvme_scratch = BUILD / f"m6-{name}-nvme-scratch.img"
    m6_nvme_scratch.write_bytes(make_m6_scratch(1024 * 1024))

    m6_sata_scratch = BUILD / f"m6-{name}-sata-scratch.img"
    m6_sata_scratch.write_bytes(make_m6_scratch(1024 * 1024))

    command = [
        qemu,
        "-machine", "q35",
        "-m", "512",
        "-smp", "4",
        "-drive", f"if=pflash,format=raw,file={firmware}",
        *platform_args,
        "-drive", f"if=none,id=m6nvme,format=raw,file={m6_nvme_scratch}",
        "-device", "nvme,drive=m6nvme,serial=falcon-m6-nvme",
        "-device", "ahci,id=m6ahci",
        "-drive", f"if=none,id=m6sata,format=raw,file={m6_sata_scratch}",
        "-device", "ide-hd,drive=m6sata,bus=m6ahci.0",
        "-netdev", "user,id=net0",
        "-device", "e1000,netdev=net0,mac=52:54:00:12:34:56,romfile=",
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

    try:
        DnsResponder()
        TcpEchoServer()
        TlsPackageServer()
    except OSError as exc:
        print(f"error: cannot start host network peers: {exc}", file=sys.stderr)
        return 1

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
