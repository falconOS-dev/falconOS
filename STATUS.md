# falconOS status

Updated: 2026-12-09

## Current milestone

**M4 complete: PCIe enumeration and a real IPv4 network stack over the Intel
e1000 NIC.** On top of the M3/M3b core the kernel now parses the ACPI MCFG
table, walks the PCIe ECAM space, maps device MMIO uncached, drives QEMU's
82540EM (`e1000`) by polling, and runs Ethernet, ARP, IPv4, ICMP, UDP, a DHCP
client, a DNS client, and a TCP client.

Verified by a clean `make clean && make test` under QEMU + OVMF with
`-smp 4`, on both the El Torito CD path and the hybrid-MBR USB path, with
user-mode networking (`-netdev user` + `e1000`) and no host network access
beyond loopback:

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
falconOS: M4 pcie OK ecam=0x00000000e0000000 buses=0..255 devices=6
falconOS: M4 e1000 OK mmio=0x0000000081000000 mac=52:54:00:12:34:56
falconOS: M4 dhcp OK ip=10.0.2.15 mask=255.255.255.0 gw=10.0.2.2 dns=10.0.2.3
falconOS: M4 arp OK gw=10.0.2.2
falconOS: M4 icmp OK gw=10.0.2.2
falconOS: M4 dns OK falcon.test=10.0.2.42
falconOS: M4 tcp OK echo=falcon-m4
falconOS: M4 core OK
```

What the self-tests actually prove:

- **M3/M3b** (unchanged): 4 GiB identity map, UEFI-derived PMM, heap
  self-test, PIT and IDT, MADT parsing, xAPIC/I/O APIC bring-up, INIT/SIPI
  AP start-up, IPI work dispatch, per-CPU LAPIC timers, and a preemptive
  round-robin scheduler. See the M3 notes below.
- **PCIe**: the RSDP -> XSDT -> MCFG path supplies the ECAM base
  (`0xe0000000`) and bus range (`0..255`); the ECAM window is mapped uncached,
  and all 6 QEMU q35 functions are enumerated through memory-mapped config
  reads.
- **NIC**: the 8086:100e function is found, BAR0 is mapped uncached, bus
  mastering and memory space are enabled, and `e1000_init` resets the
  controller, reads the MAC from RAL/RAH, clears the multicast table, and
  programs 32 RX and 8 TX descriptors with the link up.
- **DHCP**: a real DISCOVER/OFFER/REQUEST/ACK exchange with slirp's DHCP
  server yields `10.0.2.15/24`, gateway `10.0.2.2`, and DNS `10.0.2.3`.
  The test asserts the lease and the option values, not just that a packet
  was sent.
- **ARP**: the gateway MAC is resolved by a real request/reply exchange.
- **ICMP**: an echo request to the gateway is answered; the test matches the
  identifier and sequence in the reply.
- **DNS**: `falcon.test` is resolved through the slirp gateway. The test
  harness runs a DNS responder on host `127.0.0.1:53`; slirp forwards the
  guest's query for `10.0.2.2:53` to loopback, so the test is deterministic
  and offline. The test asserts the A record `10.0.2.42`.
- **TCP**: a full handshake with the host echo server on `127.0.0.1:7`
  (reachable as `10.0.2.2:7`), `PSH|ACK` data transfer, an echo compared byte
  for byte, and a graceful FIN/ACK close.

## Honest scope of M3, M3b, and M4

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
- **The NIC driver is polled.** RX/TX interrupts remain masked, so the network
  stack works without routing a PCIe INTx/MSI line. MSI/MSI-X discovery is not
  implemented.
- **Only the QEMU `e1000` (82540EM) is supported.** `virtio-net`, the real
  RTL8168, and the AX200 Wi-Fi are not implemented, and no real hardware has
  been tested.
- The network stack is IPv4-only, with one interface, a fixed 8-entry ARP
  cache, no fragmentation/reassembly, no IP options, no TCP retransmission
  timers beyond the single test path, and no socket layer or userland API yet.
- The DHCP client takes the first offer and does not implement lease renewal
  or rebinding.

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
make test   # QEMU -smp 4: CD + USB boot, all M3/M3b/M4 markers required
make run    # interactive serial console
make clean
```

`make test` starts two host-side peers on loopback before QEMU: a UDP DNS
responder on `127.0.0.1:53` that answers every A query with `10.0.2.42`, and a
TCP echo server on `127.0.0.1:7`. The guest reaches them through slirp's
gateway aliasing (`10.0.2.2` maps to host loopback), so the test needs no
internet access. If either port is already taken on the host, the harness
fails with an explicit error instead of producing a false pass.

## What is intentionally not here yet

- Cross-CPU thread scheduling and per-CPU run queues.
- MSI/MSI-X, NIC interrupts, virtio-net, RTL8168, Wi-Fi.
- Ring 3, ELF userland, syscalls, libc, shell, sockets API (M5).
- USB, NVMe, AHCI storage (M6).
- No real-hardware test. Everything so far was tested only in QEMU/OVMF.
- No Linux ABI, PE/Win32 compatibility, GUI, or browser yet. The plans are
  in `docs/BROWSER.md` and `docs/COMPATIBILITY.md`.

## Next

M5: userland ABI — ELF loader, syscalls, own libc, `init`, text shell, and a
socket API that exposes the M4 stack to user processes (plus `poll`-style
readiness), followed by the filesystem/installer work in M7.

No userland or GUI work starts before the kernel core is accepted.
