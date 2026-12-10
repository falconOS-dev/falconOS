# falconOS roadmap

## Direction

Conventional monolithic x86_64 kernel, written from scratch in freestanding
C++20 plus minimal assembly. No Linux kernel, GRUB, Limine, gnu-efi, or
third-party driver code. Vendor firmware blobs are allowed where hardware
requires them.

Userland is Unix-like: ring 3 processes, ELF64, per-process address spaces,
a POSIX-shaped syscall ABI, our own libc, a text shell, then a GUI. This is
the compatibility surface a browser engine needs.

Until milestone 11 there is no GUI. Serial and the UEFI/firmware text console
are the only output.

## Revised milestone order

Network moved from 7 to 4. A browser needs sockets, DHCP, DNS and TCP, and
those should be stable long before the compositor exists.

| # | Milestone | Done means |
|---|---|---|
| 1 | `make iso` UEFI ISO | Boots under QEMU/OVMF from CD and USB (done) |
| 2 | Custom UEFI bootloader | Loads kernel ELF, passes memory map, ACPI RSDP, framebuffer, exits boot services |
| 3 | Kernel core | GDT, IDT, paging, heap, timers, interrupts, SMP, scheduler, panic path |
| 4 | PCIe + network | PCIe enumeration; virtio-net and e1000; ARP, IPv4, ICMP, UDP, DHCP, DNS, TCP |
| 5 | Userland ABI | ELF loader, syscalls, libc, init, text shell |
| 6 | USB + storage | xHCI keyboard/mouse; NVMe; AHCI |
| 7 | Filesystem + installer | Written FS spec, mkfs, crash safety, host tests; GPT/ESP installer with explicit erase confirmation |
| 8 | TLS + packages | TLS client and signed package installer |
| 9 | Wi-Fi | AX200 firmware load, 802.11, WPA2/WPA3 |
| 10 | GPU (GP107) | Detect/registers, modeset/vsync/flip, firmware + channels, copy/fill, shaders; framebuffer fallback at every stage |
| 11 | Graphics | Compositor, anti-aliased shapes, TrueType renderer, open font, design system mockups (approval gate) |
| 12 | Window manager | Polished widgets, measured 60 fps frame times |
| 13 | Browser | Real engine bring-up on the M5/M8/M12 stack |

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

The browser also needs `poll`/`epoll`-style readiness and a fast socket API;
those are part of M5, not an afterthought.

## Browser reality check

Actual Chrome or Firefox binaries will not run on falconOS without a
Linux-compatible ABI: syscall numbers, `/proc`, `epoll`, `futex`, `mmap`
semantics, namespaces, seccomp, DRM/GBM, and a large sandbox/GPU surface.
Firefox/Gecko also depends on Rust, which this project forbids. That is a
separate, much larger compatibility project, not a normal-OS milestone.

The realistic path is to port a C++ browser engine after the POSIX layer and
GUI exist. The leading candidate is Ladybird/LibWeb (BSD-2-Clause, C++20,
own JS/CSS/layout stack, no Chromium dependency). The alternative is our
own smaller engine with a deliberately limited web subset.

This is a long pole, not a checkbox. It is scheduled as M13 so it lands
immediately after the first usable GUI, but its dependencies (M4, M5, M8,
M11, M12) must be real first. See `docs/BROWSER.md`.
