# falconOS status

Updated: 2026-12-09

## Current milestone

**M2 complete: the UEFI loader loads a real kernel ELF, exits boot services,
and hands over the memory map, ACPI RSDP, and framebuffer.**

Verified by `make test` under QEMU + OVMF, on both the El Torito CD path and
the hybrid-MBR USB path:

```text
test_iso[cdrom]: PASS
test_iso[usb]: PASS
test_iso: PASS (CD and USB)
```

The serial log for each path contains, in order:

```text
falconOS: bootloader alive
falconOS: boot services exited, entering kernel
falconOS: M2 kernel entered
falconOS: memory map entries=102 ...
falconOS: ACPI RSDP=0x... revision=2
falconOS: framebuffer 1280x800 stride=1280 format=1
falconOS: M2 boot info OK
```

The loader reads `/FALCON/KERNEL.ELF` from the FAT16 ESP, maps each PT_LOAD
segment at its physical address (`0x200000`), obtains the UEFI memory map in
loader `.bss`, finds the ACPI 2.0 RSDP in the configuration table, reads GOP
mode information, then calls `ExitBootServices` and jumps to the kernel with
the SysV ABI.

The kernel is a freestanding ELF64 binary, validates the boot-info magic and
version, rejects an empty memory map or missing RSDP, checks the framebuffer
geometry, prints the verified values to COM1, and halts. There is no paging,
interrupt, allocator, or scheduler code yet; those are M3.

## Build and tool locations

Everything generated and every host tool lives on `E:`:

- `E:\falconOS-tools\llvm-mingw` — clang/clang++/ld.lld 23.1.7
- `E:\falconOS-tools\make` — GNU make 4.4.1
- `E:\falconOS-tools\python` — embeddable Python 3.13.5
- `E:\falconOS-tools\qemu` — QEMU 10.1.94 and OVMF
- `E:\falconOS-build` — all objects, images, logs (`BUILD` in the Makefile)

The repository itself stays in OneDrive. No build output is written to `C:`.

Commands:

```sh
make iso    # build/BOOTX64.EFI, build/FALCON/KERNEL.ELF, build/falcon.iso
make test   # QEMU: CD + USB boot, all M2 markers required
make run    # interactive serial console
make clean
```

## What is intentionally not here yet

- No paging, GDT/IDT, interrupt controller, timer, heap, or scheduler (M3).
- No PCIe or network stack (M4).
- No real-hardware test. M2 was tested only in QEMU/OVMF.
- No Linux ABI, PE/Win32 compatibility, GUI, or browser yet. The plans are
  in `docs/BROWSER.md` and `docs/COMPATIBILITY.md`.
- The FAT builder is a focused deterministic 8.3 FAT16 image writer, not a
  general-purpose filesystem implementation.

## Next

M3: kernel core.

1. Boot GDT and IDT, exception handlers, and a panic path.
2. Build page tables that preserve the loader's identity map and map the
   framebuffer.
3. Add a physical page allocator driven by the UEFI memory map.
4. Add a kernel heap.
5. Program the local APIC/PIT, enable interrupts, and add a monotonic clock.
6. Bring up application processors (SMP) and a minimal scheduler.
7. Automated QEMU test: timer ticks, exception injection, allocations, and
   framebuffer fill all verified from serial.

No network, userland, or GUI work starts before M3 passes.
