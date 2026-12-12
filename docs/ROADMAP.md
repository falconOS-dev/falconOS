# falconOS roadmap

## Direction

Conventional monolithic x86_64 kernel, written from scratch in freestanding
C++20 plus minimal assembly. No Linux kernel, GRUB, Limine, gnu-efi, or
third-party kernel/driver code. Vendor firmware blobs are allowed where
hardware requires them.

Userland is Unix-like: ring 3 processes, ELF64, per-process address spaces,
a POSIX-shaped syscall ABI, our own libc, a text shell, then a GUI.

Until milestone 11 there is no GUI. Serial plus the falconOS framebuffer
text console (M8c; UEFI/firmware console output before that) are the only
output.

## Milestone order

Network moved from 7 to 4. A browser needs sockets, DHCP, DNS and TCP, and
those should be stable long before the compositor exists.

| # | Milestone | Done means |
|---|---|---|
| 1 | `make iso` UEFI ISO | Boots under QEMU/OVMF from CD and USB (done) |
| 2 | UEFI loader + kernel handoff | Kernel ELF loaded, boot services exited, memory map/ACPI/framebuffer verified by the kernel (done) |
| 3 | Kernel core | GDT, IDT, paging, heap, timers, interrupts, preemptive kernel threads, panic path (done, single CPU) |
| 3b | SMP + APIC | LAPIC + I/O APIC, IRQ routing, AP bring-up, per-CPU state, IPI work dispatch, per-CPU LAPIC timers (done; thread scheduling is still BSP-only) |
| 4 | PCIe + network | PCIe enumeration; virtio-net and e1000; ARP, IPv4, ICMP, UDP, DHCP, DNS, TCP (done for e1000 in QEMU; virtio-net, RTL8168, and NIC interrupts are not done) |
| 5 | Userland ABI | ELF loader, syscalls, libc, init, text shell, sockets, threads, poll (done in QEMU; minimal scope, see STATUS.md) |
| 6 | USB + storage | xHCI keyboard/mouse; NVMe; AHCI (done in QEMU scope; M6 block + NVMe + AHCI read/write scratch + minimal xHCI keyboard/mouse HID reports; no hubs/full HID/real hardware; no FS/VFS) |
| 7 | Filesystem + installer | Written FS spec, mkfs, crash safety, host tests; GPT/ESP installer with explicit erase confirmation; in-OS installer (done in QEMU scratch scope; FalconFS v1 + VFS + mkfs + recovery + host tests; host GPT/FAT16 ESP installer; in-kernel GPT + FAT32 ESP + FalconFS partition on marked scratch with typed confirmation; userland installer/FS verbs; boot + read persistence across reboot; no real disk/hardware; no FAT32 reader; no general userland FS API) |
| 8 | TLS + packages | TLS 1.3 client and signed package installer (done in QEMU scope; one suite ChaCha20-Poly1305 + X25519 + Ed25519, one pinned server key, self-signed test cert, `PKG1` package verify + FalconFS install, tampered/truncated rejection; no trust store/chain/name/validity/clock, no real site or CA) |
| 8c | Live console + safe live USB | Framebuffer text console + PS/2 + USB keyboard; `\FALCON\LIVE` safe mode skipping network/scratch-write tests; read-only storage probe; `make live` + `make test-live` proving no disk writes on unmarked media; no real hardware (done in QEMU scope) |
| 8d | Boot menu | Loader detects Windows Boot Manager on any volume, shows a menu, chainloads it through firmware; read-only (done in QEMU scope; fake `bootmgfw.efi`, not real Windows) |
| 8e | Dual-boot installer | Install into unallocated space only: own ESP + FalconFS partition, own UEFI boot entry, never touch Windows partitions or its ESP; typed confirmation + dry run (approved, not started) |
| 9 | Wi-Fi (RTL8852BE) | Staged port using rtw89 data under its BSD-3-Clause option (see `third_party/rtw89`). Stage 1 detect/inspect (done; verified on the real card) -> 2 power on/off (done; verified on the real card) -> 3a DMA + packet memory + flow control pre-init (done; verified on the real card) -> 3b descriptor rings (done; verified on the real card) -> 4a firmware file loaded + parsed (built, checked on the host and in QEMU) -> 4b firmware download -> 5 host commands + scan -> 6 join + WPA2 (needs AES + CCMP) -> 7 DHCP over Wi-Fi. Each stage is verified on the real laptop before the next. |
| 10 | GPU (GP107) | Detect/registers, modeset/vsync/flip, firmware + channels, copy/fill, shaders; framebuffer fallback at every stage |
| 11 | Graphics | Compositor, anti-aliased shapes, TrueType renderer, open font, design system mockups (approval gate) |
| 12 | Window manager | Polished widgets, measured 60 fps frame times |
| 13 | Browser | Ladybird/LibWeb bring-up on the M4/M5/M8/M11/M12 stack |
| 14 | Linux ABI + Chrome | Run the official Chrome Linux binary with networking, rendering, input, and a documented sandbox story |
| 15 | Windows compatibility | PE loader + Win32 API layer; `flcos convert` packages a `.exe` and reports unsupported imports at conversion time |

The real RTL8168 Ethernet driver follows the QEMU virtio-net/e1000 work in
M4 once the stack is trustworthy. Wi-Fi remains its own milestone.

## Network plan (M4, deliberately early)

1. PCIe ECAM enumeration, BAR mapping, MSI/MSI-X discovery.
2. `virtio-net` (modern PCI) and `e1000` (82540EM) in QEMU.
3. Link layer: Ethernet framing, ARP cache, IPv4, ICMP echo.
4. UDP, DHCP client, DNS resolver.
5. TCP: handshake, retransmit, receive window, close states, and a socket
   layer with non-blocking reads.
6. QEMU tests use user-mode networking and require a real DHCP lease, DNS
   answer, and TCP transfer, not just driver probe.
7. Real hardware: RTL8168 (10ec:8168) after the QEMU path is stable.

Status: steps 1, 3, 4, and 5 are done against the QEMU `e1000`, verified by a
real DHCP lease, ARP/ICMP exchange, DNS answer, and TCP echo. The QEMU test
reaches host loopback peers because slirp aliases guest destinations in
`10.0.2.0/24` to `127.0.0.1` (the nameserver `10.0.2.3` keeps the host
resolver). Step 2 (virtio-net), MSI/MSI-X, and step 7 (RTL8168) remain open.

The browser also needs `poll`/`epoll`-style readiness and a fast socket API;
those are part of M5, not an afterthought.

## Browser plan

The user chose **Ladybird/LibWeb** as the first engine: BSD-2-Clause, C++20,
its own HTML/CSS/layout/JS stack, and no Chromium or Rust dependency. It is
scheduled as M13, immediately after the first usable GUI. Its dependencies
(M4, M5, M8, M11, M12) must be real first. See `docs/BROWSER.md`.

## Chrome plan

"Actually run Chrome" is explicit. The official Chrome binary is a Linux
ELF executable, so M14 adds a **Linux ABI subsystem**, not a Chrome port:

- Linux syscall table, `/proc` and `/dev` basics, `mmap`/`mprotect` semantics.
- glibc-shaped loader support, `epoll`, `futex`, signals, `pthread`, `dlopen`.
- X11 or Wayland client surface backed by our compositor, plus fontconfig
  and clipboard.
- Software GL (SwiftShader) first; native GP107 acceleration later.
- User namespaces and seccomp are required for Chrome's sandbox. If they are
  not ready, the first milestone runs with `--no-sandbox` and is labelled
  explicitly as an insecure development mode, never as a finished browser.
- Chrome's own bundled libraries are used; falconOS does not redistribute
  Chrome.

This is large but bounded. It is separate from M13: M13 gives us a working
open-source browser sooner, while M14 targets the branded binary.

## Windows plan

`flcos convert path/to/app.exe /path/to/out/` is the requested command. A
`.exe` is machine code, not source, so "recompile" is not literally possible.
The honest design is a **binary packaging plus Win32 compatibility** step:

1. Parse the PE32/PE32+ image, architecture, subsystem, and import table.
2. Copy it into a falconOS executable container and rewrite import references
   to our Win32 shim libraries, or emit a manifest the runtime PE loader uses.
3. Check every imported DLL and symbol against the implemented surface.
   Unsupported imports fail the conversion with a list; they are never
   silently accepted.
4. At runtime, `kernel32`, `user32`, `gdi32`, `advapi32`, COM, and registry
   calls are implemented on falconOS syscalls and the GUI.
5. Managed .NET, kernel drivers, anti-cheat, and arbitrary DirectX titles are
   out of scope until separately implemented.

If source is available, the better path is a normal port: build it with our
toolchain against falconOS headers. `flcos convert` cannot recover source
from an arbitrary binary. See `docs/COMPATIBILITY.md`.

## Non-negotiable honesty

- No milestone is done because a window opens or a driver probes.
- Each one needs an automated QEMU test (or a user-run hardware procedure
  where QEMU cannot model the device) with logs in `STATUS.md`.
- Untested hardware and unsupported compatibility surfaces are labelled
  exactly that.
