# falconOS status

Updated: 2026-12-09

## Current milestone

**M1 complete: `make iso` produces a UEFI ISO that boots from CD and USB.**

Verified by `make test` under QEMU + OVMF:

- CD path: El Torito EFI boot image, firmware loads `/EFI/BOOT/BOOTX64.EFI`.
- USB path: hybrid MBR partition (type `0xEF`) containing the same FAT ESP.
- Both paths reach the serial marker
  `falconOS: M1 UEFI ISO boot OK` and shut down via `ResetSystem`.

No kernel exists yet. No memory map, ACPI, framebuffer, or disk code exists
yet.

## Build

Host toolchain (installed):

- LLVM/Clang 23.1.7 + `ld.lld` (LLVM MinGW UCRT package)
- GNU make 4.4.1
- Python 3.13
- QEMU 10.1.94
- OVMF split images: `edk2-x86_64-code.fd` + `edk2-i386-vars.fd`

Commands:

```sh
make iso    # build/falcon.iso
make test   # QEMU: CD + USB boot, serial marker required
make run    # interactive serial console
make clean
```

`build/` is generated and ignored by git.

## What is intentionally not here yet

- No UEFI memory-map/ACPI/framebuffer handoff (M2).
- No kernel, paging, interrupts, scheduler, or SMP (M3).
- No PCIe or network driver (M4).
- No real-hardware test. M1 was tested only in QEMU/OVMF.
- The ISO builder is a focused Python mkfs/mkiso, not a general-purpose
  filesystem or ISO tool.

## Next

M2: replace the hello application with a custom UEFI bootloader that:

1. loads the kernel ELF from the ESP,
2. exits boot services with a memory map,
3. passes the ACPI RSDP and framebuffer information,
4. enters the kernel.

M2 will be planned and tested before any kernel work starts.
