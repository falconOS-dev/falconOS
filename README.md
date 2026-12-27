# falconOS - 2026

A new x86_64 operating system, written from scratch in freestanding C++20
and minimal assembly. No Linux, GRUB, Limine, gnu-efi, or third-party
kernel/driver code.

- Target: QEMU + OVMF first; real machine is an i5-8400 / GTX 1050 Ti.
- Architecture: conventional monolithic kernel, Unix-like userland.
- Current state: **M8c live console + live USB complete in QEMU scope** —
  framebuffer text console, PS/2 + USB keyboard, safe `\FALCON\LIVE` mode
  that skips network/scratch-write tests and never installs or writes
  internal disks; earlier M1–M8 milestones complete. Nothing has been
  tested on real hardware. See `STATUS.md`.

## Build

```sh
make iso      # E:/falconOS-build/falcon.iso
make live     # E:/falconOS-build/falcon-live.iso (safe live USB image)
make test     # QEMU CD + USB boot test
make test-live # M8c framebuffer + keyboard + no-disk-writes test
make test-full # all QEMU + host tests
make run      # interactive serial console
make clean
```

**Live USB** (after `make live`): copy `falcon-live.iso` to a USB stick
(e.g. `dd`, BalenaEtcher, or `rufus` in DD mode; a plain FAT32 USB stick
with `EFI/BOOT/BOOTX64.EFI`, `FALCON/KERNEL.ELF`, and `FALCON/LIVE`
works too), disable Secure Boot, boot from USB. Live mode runs read-only;
it does not install anything, does not format, does not touch internal
disks. On real hardware this remains **untested**.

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
