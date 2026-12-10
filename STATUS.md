# falconOS status

Updated: 2026-12-09

## Current milestone

**M3 core complete (single-CPU scheduling), and M3b complete: the kernel brings
up the local APIC, the I/O APIC, and all application processors.** The kernel
has its own GDT/TSS, IDT, paging, physical and heap allocators, a local-APIC
timer, I/O-APIC IRQ routing, SMP AP bring-up, per-CPU state, and a preemptive
round-robin kernel-thread scheduler that still runs on the BSP only.

Verified by a clean `make clean && make test` under QEMU + OVMF with
`-smp 4`, on both the El Torito CD path and the hybrid-MBR USB path:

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
falconOS: ACPI MADT cpus=4 lapic=0x...fee00000 ioapic=0x...fec00000
falconOS: M3 pmm OK free_pages=...
falconOS: M3 heap OK total=4194272 used=0
falconOS: M3 interrupts OK ticks=...
falconOS: M3b apic OK bsp=0 cpus=4
falconOS: M3b lapic OK
falconOS: M3b ioapic OK
falconOS: M3b smp OK cpus=4
falconOS: M3b lapic timer OK cpus=4
falconOS: M3b core OK
falconOS: thread created worker-a
falconOS: thread created worker-b
falconOS: M3 scheduler OK (preemptive) threads=2 a=1 b=1
falconOS: M3 core OK
```

What the self-tests actually prove:

- **Paging**: a 4 GiB identity map using 2 MiB pages is built and loaded into
  CR3, then the framebuffer is written and read back through it. The LAPIC and
  I/O APIC 2 MiB pages are re-marked uncached and CR3 is reloaded.
- **PMM**: pages are allocated from the UEFI memory map, checked for
  4 KiB alignment and distinctness, written, read back, and freed with the
  free-page count restored.
- **Heap**: small, medium, and large `kmalloc` blocks are written and checked,
  a freed block is reused, and the used-byte counter returns to its baseline.
- **Interrupts**: `int3` is handled by the IDT, and the PIT raises at least 20
  ticks at 100 Hz.
- **ACPI/APIC**: the RSDP is followed to the MADT, which yields 4 enabled CPUs,
  the LAPIC base, the I/O APIC base and GSI base, and the IRQ0 -> GSI2
  override. The BSP reads its own APIC ID, enables the xAPIC through
  `IA32_APIC_BASE`, and keeps LINT0 in ExtINT virtual-wire mode while the
  8259 still owns the PIT.
- **LAPIC timer**: a one-shot countdown is calibrated against 20 PIT ticks.
  The BSP then runs its LAPIC timer periodically at 100 Hz and the vector
  handler is exercised.
- **I/O APIC**: IRQ0 (GSI2 per the MADT override) is programmed to vector 32
  and the 8259 is masked; the test then confirms that PIT ticks still arrive
  through the I/O APIC before reporting `M3b ioapic OK`.
- **SMP**: the BSP sends INIT, deassert, and two SIPIs to every other CPU.
  Each AP runs a real-mode -> protected-mode -> long-mode trampoline copied to
  `0x8000`, switches to the BSP's page tables, loads the shared GDT/IDT, and
  enters `ap_main` on its own fixed stack. The test waits for all 4 CPUs to be
  online.
- **IPI work dispatch**: the BSP sends vector 0x41 to each AP; each AP's
  handler runs a queued callback and records the result. The test insists that
  every AP completed the work.
- **Per-CPU timers**: every CPU's LAPIC timer must have incremented its own
  per-CPU tick counter before `M3b lapic timer OK`.
- **Scheduler**: two worker threads busy-spin and never call `thread_yield`.
  Each waits for the other to set a flag. Both flags become true only if the
  timer preempts them, and the test asserts that.

## Honest scope of M3 and M3b

- **Thread scheduling is BSP-only.** The scheduler table and context switches
  still run on the boot processor. APs come online, keep their own LAPIC timer
  running, and execute dispatched IPI work; there is no run queue per CPU and
  no cross-CPU load balancing yet.
- AP stacks are fixed at `0x10000 + apic_id * 16 KiB`, so APIC IDs must stay
  below 16. The ACPI parser caps the CPU list at 16.
- Each AP uses the shared TSS; per-CPU TSS and IST stacks are not there yet.
- The identity map does not set NX and does not separate user/kernel mappings
  yet; there is no ring 3.
- The kernel heap is a first-fit free list over one 4 MiB arena. It is real
  but minimal; it is not a slab allocator.
- The scheduler is preemptive round-robin over kernel threads with fixed
  16 KiB stacks and a 4-thread table.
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
make test   # QEMU -smp 4: CD + USB boot, all M3/M3b markers required
make run    # interactive serial console
make clean
```

## What is intentionally not here yet

- Cross-CPU thread scheduling and per-CPU run queues.
- Ring 3, ELF userland, syscalls, libc, shell (M5).
- PCIe and networking (M4, next).
- USB, NVMe, AHCI storage (M6).
- No real-hardware test. Everything so far was tested only in QEMU/OVMF.
- No Linux ABI, PE/Win32 compatibility, GUI, or browser yet. The plans are
  in `docs/BROWSER.md` and `docs/COMPATIBILITY.md`.

## Next

M4: ACPI MCFG / PCIe ECAM enumeration, BAR mapping, e1000 (and virtio-net)
drivers, then Ethernet/ARP/IPv4/ICMP/UDP/DHCP/DNS/TCP with automated QEMU
tests that require a real DHCP lease, DNS answer, and TCP transfer.

No userland or GUI work starts before the kernel core is accepted.
