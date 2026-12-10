# falconOS

A new x86_64 operating system, written from scratch in freestanding C++20
and minimal assembly. No Linux, GRUB, Limine, gnu-efi, or third-party
kernel/driver code.

- Target: QEMU + OVMF first; real machine is an i5-8400 / GTX 1050 Ti.
- Architecture: conventional monolithic kernel, Unix-like userland.
- Current state: **M1 complete** — `make iso` builds a UEFI ISO that boots
  from CD and USB under QEMU/OVMF.

## Build

```sh
make iso     # produces build/falcon.iso
make test    # QEMU CD + USB boot test, requires a serial marker
make run     # interactive serial console
make clean
```

Host requirements: clang/clang++ (with lld), GNU make, Python 3, QEMU, and
OVMF. The Makefile defaults to QEMU/OVMF under `D:/qemu/share`; override with
`QEMU=...`, `OVMF=...`, and `OVMF_VARS=...`.

## Layout

```
boot/uefi/     UEFI application (M1); becomes the bootloader in M2
tools/         FAT/ISO image builders and QEMU test harness
docs/          roadmap and browser plan
STATUS.md      current milestone, verified facts, next step
```

## Rules

- One milestone at a time: plan, build, test, then stop.
- Done means an automated QEMU test passes. Hardware-only work gets a test
  procedure and waits for real logs.
- No stubs presented as working. Untested things are labelled untested.
- The installer is never pointed at a real disk by this project; the user
  tests it on a spare drive.
