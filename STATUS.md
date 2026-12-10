# falconOS status

Updated: 2026-12-09

## Current milestone

**M4 + M5 complete.** M4 built PCIe + a real IPv4 network stack over the
Intel e1000; M5 adds a ring-3 userland ABI: per-thread user address spaces,
an ELF64 loader, kernel syscalls, an embedded `init`, an own freestanding
libc, a text shell, user threads, minimal TCP `socket`s, and `poll`, all
tested in QEMU.

**M6a (storage subset) in progress.** A shared block-device layer plus real
**NVMe** and **AHCI/SATA** read/write drivers are implemented. The automated
test proves reversible read→pattern-write→readback→restore on **QEMU scratch
images only**. **xHCI keyboard/mouse (rest of M6) is not implemented**;
**M6 is not marked complete.** No real disk is accessed for writes.

Verified by a clean `make clean && make test` under QEMU + OVMF with
`-smp 4`, on both the El Torito CD path and the hybrid-MBR USB path, with
user-mode networking (`-netdev user` + `e1000`); DNS/TCP peers are on host
loopback. Nothing has been tested on real hardware.

```text
test_iso[cdrom]: PASS
test_iso[usb]: PASS
test_iso: PASS (CD and USB)
```

### Serial log (M4 + M5 excerpt; earlier M3/M3b markers still required)

```text
falconOS: M4 pcie OK ecam=0x00000000e0000000 buses=0..255 devices=6
falconOS: M4 e1000 OK mmio=0x0000000081000000 mac=52:54:00:12:34:56
falconOS: M4 dhcp OK ip=10.0.2.15 mask=255.255.255.0 gw=10.0.2.2 dns=10.0.2.3
falconOS: M4 arp OK gw=10.0.2.2
falconOS: M4 icmp OK gw=10.0.2.2
falconOS: M4 dns OK falcon.test=10.0.2.42
falconOS: M4 tcp OK echo=falcon-m4
falconOS: M4 core OK
falconOS: M5 ring3 OK
falconOS: M5 syscalls OK
falconOS: M5 libc OK
falconOS: M5 threads OK
falconOS: M5 shell OK
falconOS: M5 sockets OK
falconOS: M5 poll OK
falconOS: M5 core OK
falconOS: M6 block OK devices=...
falconOS: M6 nvme OK sector_size=512 sectors=...
falconOS: M6 ahci OK sector_size=512 sectors=...
falconOS: M6 storage OK
```

### What M4 proves

- **PCIe**: ACPI MCFG supplies ECAM base `0xe0000000`, bus `0..255`; ECAM
  mapped uncached; all 6 QEMU q35 functions enumerated; BAR decode; bus
  mastering + memory space; MMIO mapped uncached.
- **NIC**: 8086:100e found; BAR0; reset; MAC from RAL/RAH; MTA cleared;
  32 RX + 8 TX descriptors; link up; polled RX/TX. QEMU MAC
  `52:54:00:12:34:56`.
- **DHCP**: real DISCOVER/OFFER/REQUEST/ACK; `10.0.2.15/24`, gw
  `10.0.2.2`, DNS `10.0.2.3`; options 1/3/6/51/54 parsed.
- **ARP / ICMP**: gateway MAC resolved; echo request/reply matched.
- **DNS**: `falcon.test -> 10.0.2.42`; host DNS responder on
  `127.0.0.1:53`; slirp aliasing `10.0.2.2`; deterministic, offline.
- **TCP**: handshake, `PSH|ACK`, byte-exact echo, FIN/ACK; host echo on
  `127.0.0.1:7`, reachable as `10.0.2.2:7`.

### What M5 proves

- **Ring 3 + address spaces**: per-thread CR3; kernel PML4 cloned; kernel
  maps shared + supervisor-only; private user pages at `kUserBase`
  (`0x8000000000`, PML4 slot 1); per-thread kernel + user stacks; user
  code/data GDT segments; TSS.RSP0 per thread; `iretq` to ring 3; CR3
  switch on context switch. A QEMU test enters ring 3, makes syscalls,
  reads/writes its own pages, prints, runs threads.
- **Scheduler**: table 32 threads; preemptive round-robin; kernel + user
  threads; `thread_create` kernel threads unchanged; M3 test still passes.
  **Still BSP-only**; no per-CPU run queues; no NX; no protection ring
  hardening beyond basic kernel/user page bits; kernel shares one identity
  map.
- **Syscalls** (`int 0x80`, DPL3, vector 0x80, POSIX-shaped compact args):
  `exit`, `write`, `read`, `getpid`, `yield`, `sbrk`, `thread_create`,
  `thread_exit`, `thread_join`, `socket`, `connect`, `send`, `recv`,
  `close`, `poll`. Buffer range + mapped checks; serial console in/out;
  `sbrk` page-granular user heap growth (no return-to-kernel shrink);
  `read` is non-blocking console input (serial RX); no `fork`, `exec`,
  `open`, `pipe`, `dup`, `mmap`, `kill`, `wait`, `sleep`, `poll` on
  regular files, signals, or FD tables beyond console + sockets.
- **ELF64 loader**: `ET_EXEC`, `EM_X86_64`, `PT_LOAD`, bounds checks,
  zero-fill, per-page map; embedded static `init.elf` built by
  `tools/build_userland.py` (`-mcmodel=large`, no host libc) embedded by
  `tools/bin2cpp.py`. No dynamic linking, no `ET_DYN`, no shared libraries,
  no `exec` from storage.
- **Own libc**: `_start` CRT; `mem*`, `str*`, `strtok`, `strdup`,
  `malloc/calloc/realloc/free` (K&R + accounting), `strtol`, `itoa`,
  `abs`, `rand`, `printf/family` (`%d %i %u %x %X %o %c %s %p`, `l`, `ll`,
  `z`, width, precision, `-`, `0`, `+`, space), `puts`, `getchar`,
  `read_line`, `exit`, `sbrk`, `getpid`, `yield`, `thread_*`, sockets +
  `poll`, `htons`, `htonl`, `inet_addr`, `inet_aton`. Locale-free. **No
  files** (`fopen`, `open`, `fread`, `fscanf`, `stat`, ...), no
  `stdin/stdout` buffering, no floating-point formatting, no
  `errno`-full POSIX.
- **Shell**: `help`, `echo`, `pid`, `mem`, `add`, `upper`, `clear`,
  `exit`, unknown-command reporting; `shell_exec_line` capture tested;
  `shell_repl` serial REPL provided. No filesystem commands. The automated
  test drives `shell_exec_line`, not interactive serial keystrokes.
- **Threads**: shared address space; `thread_create/fn/arg`, `thread_join`,
  `thread_exit`, `thread_yield`, `thread_id`. No TLS, no cancellation, no
  priorities, no `pthread_attr`, no per-process threads.
- **Sockets + poll**: `AF_INET`, `SOCK_STREAM`, `sockaddr_in`, POSIX byte
  order; `socket`, `connect`, `send`, `recv`, `close`, `shutdown`,
  `poll(POLLIN|POLLOUT|POLLERR|POLLHUP)`. Kernel `tcp_session_*`; up to 4
  sockets; outbound only; in-order; no out-of-order reassembly;
  retransmit only what M4 already provides (none for userland; the M4 test
  keeps its own retransmit); no UDP, no `listen`/`accept`, no `bind`, no
  DNS helper in userland, no `getaddrinfo`, no IPv6, no nonblocking flag,
  no `recv` peek, no socket options, no `select`. `POLLIN/POLLOUT/POLLERR/
  POLLHUP` semantics are a small subset; console `POLLIN` checks serial
  RX; `POLLOUT` is always ready on console.
- **Test**: `user/src/init.c` checks syscalls, libc, threads, shell,
  sockets, poll; `M5 ring3/syscalls/libc/threads/shell/sockets/poll OK`,
  `M5 core OK`. On failure it prints `M5 FAIL` lines + `M5 FAILED`.

### What M6a proves

- **Block layer**: sector reads/writes, scratch test, device registry,
  unaligned read helper; no cache; no partitioning; no FS.
- **NVMe**: PCIe class + QEMU fallback; BAR0 (incl. >4 GiB MMIO mapped
  uncached); admin + IO queues; identify controller + namespace; create
  CQ/SQ; single-sector reads/writes; namespace size + LBA size; `nvme0`.
  Supports 512/4096 LBA; tested 512. No interrupts; no shutdown; no
  multi-queue; no `PRP2`; no large transfers; no discard; no flush;
  no namespace >1; no VWC; real hardware untested.
- **AHCI/SATA**: PCIe class + QEMU fallback; ABAR (incl. >4 GiB); HBA
  reset; first ready SATA disk port; CLB/FB/command table; `IDENTIFY
  DEVICE`; 48-bit reads/writes DMA EXT; `ahci0`; tested 512. No port
  multiplier; no ATAPI; no NCQ; no interrupts; no cache flush; no port
  re-init; no hotplug; no non-512 sector; real hardware untested.
- **Safety**: automatic scratch test runs only if read-only verification
  finds `FALCON-M6-QEMU-SCRATCH-ONLY` at LBA2. Sector 1 is restored after
  testing; sector 0 is never touched. Unmarked/real disks are not written.
  QEMU scratch image paths are explicit in `tools/test_iso.py`. No real
  hardware test. Test creates scratch under `E:\falconOS-build`, not any
  mounted disk.
- **Not here**: xHCI keyboard/mouse, full M6; no USB HID; no FS; no VFS;
  no partitions; no installer.

## Honest scope (carried + new)

- M3/M3b: BSP-only scheduling; no per-CPU run queues; shared TSS; no
  IST; identity map 4 GiB shared; kernel heap 4 MiB; scheduler fixed
  16 KiB kernel stacks; no per-process memory teardown; no user namespace
  for kernel.
- M4: polled e1000 only; no virtio-net; no RTL8168; no MSI/MSI-X; no NIC
  interrupts; IPv4 only; no fragmentation/reassembly; no IP options;
  minimal TCP retransmit only in the M4 test; no TCP full close/retransmit
  timers/congestion; DHCP no renewal/rebinding; no Wi-Fi; QEMU-only
  evidence.
- M5 additions are intentionally minimal; see lists above.

## Build and tool locations

Everything generated and every host tool lives on `E:`:

- `E:\falconOS-tools\llvm-mingw` — clang/clang++/ld.lld
- `E:\falconOS-tools\make` — GNU make
- `E:\falconOS-tools\python` — embeddable Python
- `E:\falconOS-tools\qemu` — QEMU + OVMF
- `E:\falconOS-build` — all objects, images, logs (`BUILD` in the Makefile)

The repository itself stays in OneDrive. No build output is written to `C:`.

Commands:

```sh
make iso    # kernel + embedded userland init.elf + UEFI ISO
make test   # QEMU -smp 4: CD + USB boot; all M3/M3b/M4/M5/M6a markers required
make run    # interactive serial console + e1000
make clean
```

## What is intentionally not here yet

- VFS, real FS, `open/read/write/close` files, `exec`, `fork`, `wait`,
  `pipe`, `dup`, `mmap`, shell filesystem commands (M7; M6a block only).
- Full M6 xHCI keyboard/mouse.
- NVMe + AHCI real-hardware verification; MSI/MSI-X.
- Sockets beyond minimal TCP; `poll` full readiness; nonblocking I/O;
  UDP/listen/accept; DNS userland helper.
- Full POSIX, Linux ABI, Win32, `flcos convert`, GUI, browser.
- Per-process isolation hardening, NX, user/kernel hardened page
  permissions checks, signals, per-process cleanup, capabilities.
- Cross-CPU scheduling, per-CPU run queues.
- Real-hardware test; RTL8168, virtio-net, Wi-Fi.

## Next

**Remaining M6:** xHCI keyboard/mouse on the existing PCIe + MMIO-map
foundation; prove real key/mouse HID reports in QEMU with `usb-kbd` +
`usb-mouse`; keep M6 incomplete until then.

**After M6 closes:** M7 filesystem + VFS + installer; or, before more
scope, harden storage/protection.
