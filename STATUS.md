# falconOS status

Updated: 2026-12-09

## Current milestone

**M3 core complete (single CPU): the kernel has its own GDT/TSS, IDT, paging,
physical and heap allocators, PIC/PIT interrupts, and a preemptive round-robin
kernel-thread scheduler.**

Verified by a clean `make clean && make test` under QEMU + OVMF, on both the
El Torito CD path and the hybrid-MBR USB path:

```text
test_iso[cdrom]: PASS
test_iso[usb]: PASS
test_iso: PASS (CD and USB)
```

Each serial log contains, in order:

```text
falconOS: bootloader alive
falconOS: boot services exited, entering kernel
falconOS: M3 kernel entered
falconOS: paging identity map 4 GiB, 2 MiB pages
falconOS: M3 framebuffer OK 1280x800
falconOS: GDT and TSS loaded
falconOS: IDT loaded
falconOS: PMM free_pages=... max_pages=1048576
falconOS: heap arena=4096 KiB
falconOS: M3 pmm OK free_pages=...
falconOS: M3 heap OK total=4194272 used=0
falconOS: M3 interrupts OK ticks=...
falconOS: thread created worker-a
falconOS: thread created worker-b
falconOS: M3 scheduler OK (preemptive) threads=2 a=1 b=1
falconOS: M3 core OK
```

What the self-tests actually prove:

- **Paging**: a 4 GiB identity map using 2 MiB pages is built and loaded into
  CR3, then the framebuffer is written and read back through it.
- **PMM**: pages are allocated from the UEFI memory map, checked for
  4 KiB alignment and distinctness, written, read back, and freed with the
  free-page count restored.
- **Heap**: small, medium, and large `kmalloc` blocks are written and checked,
  a freed block is reused, and the used-byte counter returns to its baseline.
- **Interrupts**: `int3` is handled by the IDT, and the PIT raises at least 20
  ticks at 100 Hz.
- **Scheduler**: two worker threads busy-spin and never call `thread_yield`.
  Each waits for the other to set a flag. Both flags become true only if the
  timer preempts them, and the test asserts that. The kernel then reports
  `M3 scheduler OK (preemptive)`.

## Honest scope of M3

- **Single CPU only.** This machine boots with `-smp 1`. There is no local
  APIC driver and no application-processor bring-up. SMP is deferred to an
  explicit **M3b** and is not claimed.
- Interrupts use the legacy 8259 PIC and PIT, not the local APIC timer.
- The identity map does not set NX and does not separate user/kernel mappings
  yet; there is no ring 3.
- The kernel heap is a first-fit free list over one 4 MiB arena. It is real
  but minimal; it is not a slab allocator.
- The scheduler is preemptive round-robin over kernel threads with fixed
  16 KiB stacks and a 4-thread table. It is not an SMP scheduler.
- No process model, VFS, syscalls, or userland yet.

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
make test   # QEMU: CD + USB boot, all M3 markers required
make run    # interactive serial console
make clean
```

## What is intentionally not here yet

- SMP/APIC bring-up and per-CPU data (planned as M3b).
- Ring 3, ELF userland, syscalls, libc, shell (M5).
- PCIe and networking (M4).
- USB, NVMe, AHCI storage (M6).
- No real-hardware test. Everything so far was tested only in QEMU/OVMF.
- No Linux ABI, PE/Win32 compatibility, GUI, or browser yet. The plans are
  in `docs/BROWSER.md` and `docs/COMPATIBILITY.md`.

## Next

M3b (if approved): local APIC, I/O APIC, SMP AP bring-up, per-CPU GDT/TSS/IDT
stacks, and a scheduler that can run across CPUs. After that, M4 is PCIe and
the network stack.

No network, userland, or GUI work starts before the kernel core is accepted.
