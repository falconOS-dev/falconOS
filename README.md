# falconOS

A new x86_64 operating system, written from scratch in freestanding C++20
and minimal assembly. No Linux, GRUB, Limine, gnu-efi, or third-party
kernel/driver code.

- Target: QEMU + OVMF first; real machine is an i5-8400 / GTX 1050 Ti.
- Architecture: conventional monolithic kernel, Unix-like userland.
- Current state: **M2 complete** — the UEFI loader loads a kernel ELF, exits
  boot services, and hands over the memory map, ACPI RSDP, and framebuffer.
  Verified under QEMU/OVMF from both CD and USB.

## Build

```sh
make iso     # E:/falconOS-build/falcon.iso
make test    # QEMU CD + USB boot test, requires all M2 serial markers
make run     # interactive serial console
make clean
```

All host tools and all build output live on `E:` by default:

- tools: `E:\falconOS-tools` (clang/clang++, lld, make, Python, QEMU, OVMF)
- build: `E:\falconOS-build` (`BUILD` in the Makefile)

Override with `BUILD=...`, `PYTHON=...`, `QEMU=...`, `OVMF=...`, and
`OVMF_VARS=...`. Nothing generated is written to `C:`.

## Layout

```
boot/uefi/     UEFI loader: reads the kernel, builds boot info, exits services
kernel/        Freestanding ELF64 kernel (M2 entry; M3 core next)
common/        Boot-info ABI shared by loader and kernel
tools/         FAT/ISO image builders and QEMU test harness
docs/          roadmap, browser plan, compatibility plan
STATUS.md      current milestone, verified facts, next step
```

## Rules

- One milestone at a time: plan, build, test, then stop.
- Done means an automated QEMU test passes. Hardware-only work gets a test
  procedure and waits for real logs.
- No stubs presented as working. Untested things are labelled untested.
- The installer is never pointed at a real disk by this project; the user
  tests it on a spare drive.
