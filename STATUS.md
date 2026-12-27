# falconOS status - 2026

We Are Currently in beta phase don't quote us on anything.

Updated: 2026-12-11

## Current milestone

**M9 Wi-Fi, stage 4a (RTL8852BE): the firmware file.** Stage 3b ran on the
laptop (`rings programmed; firmware command channel running`). Stage 4 was
split: **4a** gets Realtek's firmware into the kernel and parses it (no chip
access, so it can be checked exactly); **4b** sends it to the chip. The
firmware (`rtw8852b_fw-2.bin`, 1,594,394 bytes, firmware 0.29.29.19) is a
vendor binary kept **outside the repository**: `tools/fetch_rtw89_fw.py`
downloads it and checks a pinned SHA-256, and `make live` copies it unmodified
into the live image as `\FALCON\RTW8852B.FW` (Makefile `RTW89_FW`); its
licence is in `third_party/rtw89/`. **Boot info is now version 3** (184 bytes,
adds the firmware address and size); the UEFI loader reads the file if present
and the kernel receives it (anything not wholly below 4 GiB is ignored).
`kernel/rtw89_fw.cpp` parses the container, picks the image the 8852B driver
would (the CE build if there is one, else the normal build; highest revision
not above the chip's; never an `mp` image), and reads the version-0 image
header: version, commit, build date, a 64-byte dynamic header, and each
section's type, chip address (masked to 29 bits), length (+8 with a checksum)
and security-signature bytes (accounted for, not downloaded). Header, sections
and signatures must add up to the image exactly. Refused with a message rather
than guessed at: header version 1, key-pool security sections (secure boot),
cut-off or out-of-range data. New read-only command **`wifi fw`** reports it
all; with a card it reads the chip revision from `SYS_CFG1`, without one it
checks the file as revision 2. For revision 2 it reports a CE image at 0xe10c0
(327,008 bytes) with **three sections: type 2 (311,456 bytes to chip address
0x18970000, 155 packets of 2020), type 1 (13,360 bytes to 0x18e12400, 7
packets) and type 9 security (2,048 bytes to 0x18e11920, 2 packets): 326,864
bytes in 164 packets**. **Tested:** `tests/host/test_rtw89_fw.cpp` parses the
real file and compares with values read independently in Python (offsets,
sizes, section table, dynamic header, version, date, FNV-1a checksum
0x181f92c7), plus synthetic files and the selection rules; eleven deliberate
parser breakages are each caught. `make test-wifi` boots the live ISO in QEMU
and checks the whole path (loader, boot info, kernel, parser) reports the same
numbers. **Not tested:** secure-boot status (an eFuse read, part of 4b) and the
download itself. Stage 4b (next): send the header and sections through the
firmware command channel and wait for the chip to start it.

**M9 Wi-Fi, stage 3b (RTL8852BE): DMA descriptor rings. Verified on the real
card: `rings programmed; firmware command channel running`.** Stage 3a ran on
the laptop (`DMA pre-init complete`). 3b adds **`wifi rings`** (after
`wifi on` and `wifi dma`), the first stage that **hands memory to the
chip**. It allocates, below 4 GiB (inside the kernel's identity map and
zeroed by the page allocator): a 7-ring TX descriptor pool (ACH0-3, CH8,
CH9 and CH12, the firmware command channel; 256 descriptors x 8 bytes
each), a 2-ring RX descriptor pool (RXQ, RPQ), and **512 receive buffers
of 11498 bytes** (3 contiguous pages each, about 6 MiB; rtw89's size, so
no later resize is needed). Every RX descriptor is filled to point at its
own buffer. It then **enables PCI bus mastering** (the chip fetches
descriptors by DMA), and runs rtw89's ring sequence: stop DMA and clear
indexes (so it is repeatable), program each ring's count, descriptor-RAM
allocation and base address (low and high halves), reset the descriptor
RAM and wait for it, stop every TX channel except CH12, then turn PCIe IO
and host TX/RX DMA on. **Nothing is transmitted and nothing is queued; the
RX rings stay empty until firmware runs.** The command prints where the
memory landed, the PCI command register, a readback of every ring's base
and count (flagging any mismatch), and the DMA/BD registers. Like the other
write stages it acts only on a device with ID 10ec:b852/b85b.
`rtw89_make_tx_bd` / `rtw89_make_rx_bd` build descriptors (length, last-
segment bit, address bits 32-39 in option bits 13:6), checked byte for byte
and ready for the firmware-download stage. **Tested:**
`tests/host/test_rtw89_rings.cpp` on the shared simulated chip: the full
register-write order (about 45 writes) against a hand-transcribed list,
every ring's base/count/BD-RAM value including an address above 4 GiB
reaching DESA_H, the final DMA state (only CH12 and PCIe IO running),
repeatability, refusal with the MAC off or the DMAC not enabled, a
descriptor RAM reset that never finishes (gives up at ~2 ms, host DMA left
off), DMA that will not idle (touches no ring registers), a chip that stops
answering, and the descriptor bytes. Nine deliberate code breakages are
each caught. **Not tested:** that the real chip accepts it, and **whether
the system's IOMMU lets the chip reach this memory** (real hardware only;
the readback cannot show a blocked DMA until something is transmitted).
Stage 4 (next): load the firmware through CH12.

**M9 Wi-Fi, stage 3a (RTL8852BE): DMA, packet memory and flow-control
pre-init. Verified on the real card: `DMA pre-init complete`.** Stage 2 ran on the laptop: `wifi on` reported
`MAC is powered on`. Stage 3 was split because the descriptor rings are a
large piece of their own; **3a** is everything before firmware download
that is pure register work, **3b** (next) adds the rings. New command
**`wifi dma`** (after `wifi on`) runs, in rtw89's order and for the 8852B:
host TX/RX DMA enable; DMAC function enable + dispatcher clock; **DLE**
(on-chip packet memory) in the firmware-download layout (WDE 64-byte pages
0+1024, PLE 128-byte pages 64+960, PLE quotas c2h 16 / h2c 48, WDE WCPU
minimum 48; the layout is asserted at compile time to use the whole
196608-byte FIFO) and waits for both memories to report ready; **HFC**
flow control for the host-to-chip command channel only (precedence 40); and
the **PCIe link setup** (L1-off power-off, analog power cut, HCI LDO, PHY
register writes through MDIO, a link-rate check and PHY calibration-enable
clear with the PCIe L1 control byte restored afterwards, wake control, LBC
watchdog, debug and keep-register bits, DMA stop, wait for idle, descriptor
index clears, bus mode: 2048-byte TX burst, 128-byte RX burst, 8 tags, WD
intervals). It stops there: **DMA stays stopped and no memory is handed to
the chip.** Register work and the PHY/PCI-config writes touch the chip, so
like `wifi on` it acts only on a device with ID 10ec:b852/b85b. Each wait
is bounded; failures name the step, register and last value, and the output
lists the last phase that completed. **Tested:** `make test-rtw89-host` now
also runs `tests/host/test_rtw89_dma.cpp` on a shared simulated chip
(`tests/host/fake_rtw89.h`, extended with the MDIO PHY interface, DLE ready
bits, DMA-busy bits and PCI config space): the complete register-write
order and width against a hand-transcribed list (about 80 writes), every
final register value, refusal when the MAC is off, DLE never ready, a stuck
PHY access, DMA that never idles, an unsupported link rate, a chip that
stops answering, and that the PCIe L1 byte is restored. Eight deliberate
code breakages (dropped write, wrong bound, wrong precedence, wrong order,
MDIO page bug, no L1 restore, wrong quota, skipped DMA stop) are each
caught. **Not tested:** that the real chip accepts it; the simulated chip is
my reading of the driver. Stage 3b: descriptor rings. Stage 4: firmware.

**M9 Wi-Fi, stage 2 of 7 (RTL8852BE): power the MAC on/off. Verified on the
real card: `wifi on` reports `MAC is powered on`.** Stage 1
ran on the laptop: the card is `02:00.0 10ec:b852` (class 0280) and its
registers read back as normal, differing values (chip alive and
reachable). Stage 2 adds **`wifi on`** and **`wifi off`**, which run
Realtek's MAC power-on / power-off sequence for the 8852B
(`kernel/rtw89_power.cpp`, transcribed from `rtw8852b_pwr_on_func` /
`rtw8852b_pwr_off_func`, plus the XTAL-SI analog-side write helper). The
first power-on runs before eFuse data exists, so the eFuse-dependent
voltage tuning is skipped exactly as rtw89 does. A MAC that is already ON
is powered off first (rtw89 does the same). Every wait is bounded (20 ms
polls, 50 ms XTAL SI), an all-ones read aborts immediately ("chip stopped
responding"), and a failure names the step plus the register and last
value. **Safety:** unlike stage 1 this *writes* to the chip, so it acts
only on a device with ID 10ec:b852/b85b, refuses if the card is not in
PCI D0, and cannot be aimed at another device by address. A new
`kernel/tsc.cpp` gives microsecond delays from the TSC because syscalls
run with interrupts off (timer ticks would not advance); it is
calibrated at boot (`falconOS: tsc N MHz`). **Tested:**
`make test-rtw89-host` runs the exact sequencing code against a simulated
chip and checks the order and width of every register write against a
hand-transcribed list, the final register state, off/on/cycle, a ready bit
that never appears (gives up at ~20 ms after 6 writes), a stuck XTAL SI, a
chip that stops answering, and power-state decoding; four deliberate code
breakages are each caught. `make test-wifi` checks the new commands refuse
cleanly when no card is present. **Not tested:** whether the real chip
accepts the sequence; that needs the laptop. The simulated chip encodes my
reading of the driver, so it checks transcription and control flow, not
hardware behaviour. Next (stage 3): firmware download.

**M9 Wi-Fi, stage 1 of 7 (RTL8852BE): detect + inspect, read-only.**
Target card: Realtek RTL8852BE (PCI 10ec:b852 or b85b) in the IdeaPad.
Approach agreed with the user: a staged port that reuses register facts
from the Linux `rtw89` driver under its **BSD-3-Clause** option
(attribution in `third_party/rtw89/`); everything else is written for
falconOS. This relaxes the earlier "no third-party driver code" rule for
this driver only. New shell commands: **`lspci`** (list PCI devices with
vendor/class names, marks the RTL8852BE) and **`wifi [bb:dd.f]`**
(finds the card, prints IDs, command/status, PM state, PCIe link,
MSI/MSI-X, BARs, then maps BAR2 and reads `SYS_ISO_CTRL/FUNC_EN`,
`SYS_PW_CTRL`, `SYS_CLK_CTRL`, `SYS_CFG1`, `SYS_STATUS1`,
`WCPU_FW_CTRL`). Strictly read-only: it never powers the chip on, loads
firmware, starts DMA, or transmits. The only PCI write is setting the
memory-decode bit if firmware left it off (reported when it happens).
`wifi bb:dd.f` inspects a named device, so it still works if the card
reports an ID we do not know. `make test-wifi` (in `test-full`) checks
lspci, not-found, manual address, no-BAR2 stop, the real
map-and-read path on QEMU's VGA card (which has a memory BAR2), and
rejection of a bad/absent address. **Not testable in QEMU:** the actual
RTL8852BE (this QEMU has no such device and cannot fake PCI IDs), so
what its registers return is unknown until the laptop run. All-ones
means it is powered down (stage 2's job).
Firmware (`rtw8852b_fw.bin`, linux-firmware) and the large PHY/RF tables
arrive in later stages. WPA2 needs AES + CCMP, which falconOS lacks.

**M8d boot menu complete in QEMU scope.** The UEFI loader scans every
FAT volume the firmware exposes for `\EFI\Microsoft\Boot\bootmgfw.efi`.
If one exists it shows a menu (falconOS, Windows Boot Manager; Up/Down +
Enter, number keys, 10 s countdown to the first entry, any key stops the
countdown) and can chainload Windows with `LoadImage`/`StartImage` using
the file's real device path, so the boot manager finds its own BCD. With
no Windows present there is no menu and boot is unchanged. The menu is
**read-only**: no disk writes, no NVRAM writes, no changes to Windows
files. `tools/mkfat.py` gained VFAT long names (`Microsoft` +
`MICROS~1` alias) to build a Windows-shaped test volume.
`make test-menu` (in `test-full`) boots the live ISO beside a second disk
holding a **fake** `bootmgfw.efi` (a test program, not Windows) and
checks: arrows+Enter and number key reach it with a device handle;
Enter on entry 1 and the countdown boot the falconOS kernel; the fake
Windows disk is byte-identical afterward.
**Not tested:** real Windows 11 boot; BitLocker. Booting with Secure Boot
off can make BitLocker ask for its recovery key, and chainloading changes
what the TPM measures. **Have your recovery key before trying.** The
firmware's own boot menu (BIOS F12) still lists Windows Boot Manager
directly, unchanged. Menu needs firmware keyboard input (works on most
laptops); no mouse; text-mode only.

**M8c live console + live USB complete in QEMU scope.** Framebuffer text
console, PS/2 + USB keyboard console input, safe live-boot mode with no
disk writes; see **M8c** below. **`make live`** + **`make test-live`**
pass; `make test-full` passes. No real hardware tested.

**M4 + M5 complete.** M4 built PCIe + a real IPv4 network stack over the
Intel e1000; M5 adds a ring-3 userland ABI: per-thread user address spaces,
an ELF64 loader, kernel syscalls, an embedded `init`, an own freestanding
libc, a text shell, user threads, minimal TCP `socket`s, and `poll`, all
tested in QEMU.

**M6 complete in QEMU scope.** A shared block-device layer, real **NVMe**
and **AHCI/SATA** read/write, and minimal **xHCI keyboard + mouse HID
reporting** are implemented. Block testing uses **QEMU scratch images only**;
xHCI testing injects real key + mouse events with QMP. **xHCI is minimal**
(no hubs, no full descriptor stack, no boot-protocol control, no interrupts);
**console keyboard integration arrives in M8c**; **no real hardware has been
tested**; **M6 adds no filesystem/VFS itself**. No real disk is accessed
for writes.

**M7 complete in QEMU scope.** **FalconFS v1**, an append-only log
filesystem with CRC32-checked headers + payload + commit records, atomic
commit, incomplete-tail + committed-record recovery checks, hierarchical
create/overwrite/delete, directory listing + stat, and **kernel VFS**
mount/read/write/list/stat/mkdir/delete. **mkfs** is provided in-kernel +
`tools/mkfs_falconfs.py`. **Crash-safety + replay tests** run on QEMU
scratch + host; independent tests cover incomplete header/payload/commit
tails + corruption + append reuse. **Only explicitly marked scratch** is
formatted; no real disk. No userland FS syscalls/shell commands in M7a.

**M7b GPT + ESP installer.** `tools/installer.py` creates a raw scratch
`.img` with protective MBR, GPT header + partition entries, primary +
backup checksums, one **EFI System Partition**, and a prebuilt FAT16 ESP
image containing `BOOTX64.EFI` + `FALCON/KERNEL.ELF`. Requires explicit
erase confirmation. **Refuses block devices**, device namespaces,
non-regular outputs, non-raw/non-scratch formats. Automated test verifies
format + CRCs + FAT16 + partition + embedded boot contents by **booting
installed scratch disk without CD**; M4 markers confirm full boot. **No
real-disk test; no user test on a spare drive; no in-kernel installer;
no real disk accessed.**

**M7c in-OS installer + FAT32 ESP + persistent FalconFS data partition.**
The kernel now formats and populates the install target itself:
`kernel/fat32.{h,cpp}` writes a **FAT32** ESP (>= 65525 clusters, two FATs,
FSInfo, backup boot sector, `EFI/BOOT/BOOTX64.EFI`, `FALCON/KERNEL.ELF`) and
`kernel/m7_installer.{h,cpp}` writes protective MBR + primary/backup GPT,
then a **FalconFS v1** partition beside the ESP. The bootloader keeps the
raw `BOOTX64.EFI` and `KERNEL.ELF` images in boot-info, so the kernel can
copy them into the new ESP without embedding itself twice. The kernel
enforces the same scratch-only rule: the disk must carry
`FALCON-M6-QEMU-SCRATCH-ONLY` at LBA2, and installation additionally
requires the exact typed confirmation `ERASE FALCONOS`. Userland gained
`install`, `fsmount`, `fswrite`, `fscat`, `fsmkdir`, `fsls` (syscalls
15-20) so the shell can drive it. The automated test
`tools/test_inos_installer.py` (`make test-inos-installer`, part of
`make test-full`) boots the ISO, checks the confirmation refusal path,
installs, mounts FalconFS, writes `/persist/marker`, checks the GPT/FAT32
structures host-side, then **reboots the same image with no CD** and reads
the marker back. **No real disk, no real hardware, no spare-drive user
test.**

**M8 complete in QEMU scope.** The kernel has a **TLS 1.3 client** with the
single suite `TLS_CHACHA20_POLY1305_SHA256` (0x1303), an **X25519** key share,
and **Ed25519 CertificateVerify**. The server certificate is authenticated
against one Ed25519 key compiled into the kernel (pinning); there is no
system trust store. The crypto primitives are written from scratch
(SHA-256, SHA-512, HMAC-SHA256, HKDF, ChaCha20-Poly1305, X25519, Ed25519
verification) and pass RFC/host vectors. The automated test uses a local
Python `ssl` server with a deterministic **self-signed Ed25519** certificate
and a signed **`PKG1`** package. The guest completes the handshake over QEMU
slirp, verifies the certificate signature + CertificateVerify + server
Finished, fetches the package, verifies its Ed25519 signature, **rejects
tampered and truncated copies**, installs the payload into FalconFS, and
reads it back. **Not implemented**: certificate chains/name/validity checks
(no clock yet), revocation, real CAs, client certificates, session
resumption, 0-RTT, multiple suites/groups/signature algorithms, a
cryptographic entropy source, and concurrent connections. **No real TLS
site, real CA, or real package repository was tested.**

**M8c live console + live USB mode.** The kernel renders every serial byte
(output) to a **framebuffer text console** (public-domain 8x8 `font8x8`
printable-ASCII glyphs, integer scaling, scrolling, wrapping, backspace,
`\n`/`\r`, tabs, ANSI `ESC[2J` + `ESC[01;01H` clear/home; black
background, light-grey text); output remains on serial too. Console **input**
comes from a shared 256-byte ASCII ring fed by **PS/2 i8042** (scancode set
2 + controller translation to set 1; shift/caps/ctrl, backspace, Enter,
Esc, Tab, punctuation, keypad, extended-prefix tolerant; keyboard + aux
ports polled) and **xHCI
boot-protocol keyboards** (8-byte HID reports; shift + HID usage mapping;
newly pressed usages per report; release diffing; Ctrl letters; `xhci_poll`
pumping; keyboard vs mouse report disambiguation). Duplicate suppression
drops a same-key copy from the other source within 2 ticks (QEMU injects
one key to both controllers). Serial RX still works; console `read` returns
keyboard first then serial; console `POLLIN` checks keyboard + serial.

**Live safe mode.** The UEFI loader sets `FALCON_BOOT_FLAG_LIVE` when
`\FALCON\LIVE` exists on the boot volume; `kernel/bootmode` records it;
**`SYS_BOOTMODE` (syscall 21)** reports `FALCON_BOOT_FLAG_LIVE`. In live
mode the kernel skips `net_selftest`, the M6 scratch-write test, M6 xHCI
scratch test, `m7_selftest`, `m8_selftest`, and userland socket/poll tests;
it runs **`m6_storage_probe()`** — PCIe scan + read-only NVMe/AHCI
enumeration, no block reads or writes, **no format, no mount write, no
package install**; storage stays blocked for anything mutating because the
`FALCON-M6-QEMU-SCRATCH-ONLY` (LBA2) marker checks are unchanged in M6/M7
write paths and the in-OS installer. **xHCI** (+ keyboard) and storage
probes still run. **Nothing in live mode installs to or writes an internal
disk; unmarked disks are neither read-destructively nor written.**
**Live hard stop:** `block_write()` returns false unconditionally in live
mode — every disk write in the kernel (NVMe, AHCI, FalconFS, FAT32,
mkfs, in-OS installer) funnels through it; `m7_installer_install`
additionally refuses in live mode. No disk write can occur in live mode,
marked scratch or not, internal or removable. Verified in QEMU by an
explicit `install 0 ERASE FALCONOS` attempt in `test-live` plus
before/after SHA-256 hashes of unmarked disks.

**`make live`** builds `build/falcon-live.iso` (`falcon-live.iso`; same
loader + kernel + `FALCON/LIVE` on a fresh FAT ESP; hybrid MBR ISO, USB
bootable; **Secure Boot must be off**). **`make test-live`**
(`tools/test_live.py`, part of `make test-full`) runs two QEMU cases:

1. **usb**: hybrid ISO via `usb-storage` on qemu-xhci + `usb-kbd`; unmarked
   1 MiB NVMe + SATA scratch images attached; SHA-256 before/after;
   QMP keyboard inject `echo livekey`; framebuffer screendump check.
2. **ps2**: ISO as CD, no USB keyboard; i8042 keyboard; QMP inject
   `echo ps2key`; framebuffer screendump check.

Both check key-source markers (`M8c xhci key=` / `M8c ps2 key=`), shell
echo output, framebuffer non-black output, live markers, absence of
forbidden M4/M7/M8 + panic markers, `M5 core OK`, live-boot marker
`live boot flag set`, console `M3 framebuffer OK` + `M8c console ready`
(+ `M8c keyboard init`, `M8c live console ready`); unmarked NVMe/SATA
images byte-identical afterward. Framebuffer pixel format supports the
UEFI `PixelFormat` + `PixelBitMask` fields recorded by the loader; Falcon
renders 32-bpp pixels; `paging_map_mmio` maps framebuffers above 4 GiB;
`paging_init` remains 4 GiB identity + MMIO mappings. **Boot-info v2**
(`FalconBootInfo` 168 bytes; `FalconFramebuffer` 48 bytes; masks); clean
rebuild required.

**Real test machine correction:** the live-USB tests below ran on a
**Lenovo IdeaPad laptop with an Intel Core i3-N305** (Alder Lake-N, 8
E-cores, no COM1 UART, internal keyboard on i8042/EC), **not** the
i5-8400 / B360M DS3H desktop. Earlier commit messages that name the
desktop are wrong about the machine; the fixes themselves stand. The
desktop target remains untested.

**Real-hardware checkpoint (not a clean boot yet):** safe live USB on the
laptop reached framebuffer output and `M3 interrupts OK`
before `SMP: APIC id out of range`. Root cause: raw APIC IDs are not
necessarily `< kMaxCpus`; `kMaxCpus` is a physical-CPU count, not an
APIC-ID bound. APIC IDs are now remapped to dense CPU slots; LAPIC
timer/IPI, AP startup, IPI test, and `smp_online_count` no longer assume
raw-ID array indices. QEMU regression tests pass; **real retest needed**.

**Follow-up real checkpoint:** `M3b lapic OK`, `M3b ioapic OK`, then
`SMP: not all APs came online`. Found a second independent truncation in
`kernel/ap_trampoline.S`: AP APIC ID read from LAPIC was `andl $15`
(masked to four bits) before `ap_main`, and per-CPU temporary stack
selection used the truncated value. Removed the mask; full 8-bit xAPIC ID
is passed; temporary stacks no longer collide on low-nibble collisions;
`movq %rdi` preserves it. `smp_boot_aps` timeout now prints `online=`,
`registered=`, per-CPU `APICid+/-`. QEMU `test-full` regression passes;
which real APs remain offline still needs the diagnostic real log.
**Real retest after `02e8809`: SMP completes; kernel reaches `falconOS$`
shell; `help` prompt is shown.**

**Keyboard real checkpoint:** massive phantom `command not found`
scrolling + random letters/Enter without typing; keyboard unreliable.
**Root cause found and reproduced in QEMU:** the laptop has no COM1
UART. An unbacked I/O port reads `0xFF`, so the line-status register
reported "data ready" forever and console `read` returned endless `0xFF`
bytes from a nonexistent serial port; lines filled with junk
(`command not found`) and real keystrokes were buried in it. Per-key
debug markers were also printed to the screen, interleaving with typed
text. **Fix:** `serial_init` probes the UART (scratch-register
round-trip + LSR != 0xFF); with no UART, serial input is never read and
serial output is skipped. Key-source markers and raw xHCI report dumps
now go to the UART only (`serial_debug_write`), never the screen.
Earlier PS/2 hardening (ACKs, set 2 + translation, stale-input drain,
extended-shift filtering) and HID punctuation fixes remain.
**New test** `tools/test_live_noserial.py` (part of `make test-live`):
boots the live ISO with `-serial none`, reads the framebuffer text back
by matching `font8x8` glyphs, types `echo nouart` on the PS/2 keyboard,
and requires the echoed command + output and **no** `command not found`
/ panic on screen. It failed with the exact laptop symptom before the
fix and passes after. **Real laptop retest still needed.**

**Not tested**: real laptop keyboard/framebuffer-after-SMP/firmware; USB
keyboards beyond QEMU `usb-kbd`; PS/2 keyboards on real i8042; real USB
controller/hubs; keyboard repeat; keyboard LEDs/caps indicator;
extended/navigation keys in the shell line editor; non-ASCII; higher
video modes; framebuffer console scrollback history; Secure Boot. Real
hardware claims remain explicitly open except the M3 checkpoint above.
Live mode is safe because nothing is installed and `block_write()`
rejects all disk writes in live mode; non-live existing write paths
still require scratch marker + explicit confirmation.

**M5 scheduler fix.** A 16 KiB per-thread kernel stack overflowed under the
enlarged syscall path (the FS syscalls added a large stack frame), corrupting
the adjacent heap block. Stacks are now 32 KiB, the FS syscalls are split
into a separate `noinline` handler so they no longer inflate every syscall's
frame, and newly created threads are linked into the run queue only after
their frame and links are complete. **This is still a fixed-size stack with
no guard page and no stack overflow detection**; a deeper call chain can
recur.

Verified by a clean `make clean && make test-full` under QEMU + OVMF with
`-smp 4`, on both the El Torito CD path and the hybrid-MBR USB path, with
user-mode networking (`-netdev user` + `e1000`); DNS/TCP peers and the M8
TLS package server are on host loopback. `test-full` also runs the xHCI
injector, the M8c live-console test (`test-live`), the FalconFS host
tests, the host GPT/ESP installer, the in-OS installer + reboot-persistence
test, the host crypto vector test, and the host-socket TLS + package test.
Nothing has been tested on real hardware.

```text
test_iso[cdrom]: PASS
test_iso[usb]: PASS
test_iso: PASS (CD and USB)
test_xhci: PASS (keyboard + mouse HID reports)
test_live: PASS (USB + PS/2 live boot, no disk writes)
test_falconfs: PASS (mkfs + format + replay + incomplete tails + corruption + reuse)
test_installer: PASS (GPT + ESP + CRC + scratch + boot-without-CD)
test_inos_installer: PASS (typed confirm + refusal, GPT, FAT32 ESP, FalconFS mount/write, reboot-from-disk, persistence read)
test_crypto: PASS (SHA-256/SHA-512/HMAC/HKDF/ChaCha20-Poly1305/X25519/Ed25519 vectors)
test_tls: PASS (TLS 1.3 + signed package over host sockets)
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
falconOS: M6 xhci ready slots=...
falconOS: M6 xhci keyboard OK
falconOS: M6 xhci mouse OK
falconOS: M6 xhci OK
falconOS: M7 mkfs OK
falconOS: M7 vfs OK
falconOS: M7 falconfs OK
falconOS: M7 crashsafe OK
falconOS: M7 core OK
falconOS: M8 tls OK suite=chacha20-poly1305
falconOS: M8 package OK name=m8.txt payload=23
falconOS: M8 core OK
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
  `read` is non-blocking console input (PS/2 + USB keyboard, serial RX);
  `SYS_BOOTMODE` (21); no `fork`, `exec`,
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
  POLLHUP` semantics are a small subset; console `POLLIN` checks keyboard
  + serial RX; `POLLOUT` is always ready on console.
- **Test**: `user/src/init.c` checks syscalls, libc, threads, shell,
  sockets, poll; `M5 ring3/syscalls/libc/threads/shell/sockets/poll OK`,
  `M5 core OK`. On failure it prints `M5 FAIL` lines + `M5 FAILED`.

### What M6 proves

**Storage**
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
- **Reversible scratch test**: read original → write pattern → readback →
  restore original on marked scratch sector 1; repeated for NVMe + AHCI.
- **Safety**: scratch test runs only if read-only verification finds
  `FALCON-M6-QEMU-SCRATCH-ONLY` at LBA2. Sector 0 is never touched.
  Unmarked/real disks are not written. QEMU scratch paths are explicit in
  `tools/test_iso.py`. Test scratch lives under `E:\falconOS-build`, not
  any mounted disk. No real hardware test.

**xHCI keyboard/mouse**
- PCIe class 0x0C/0x03/0x30; BAR0 incl. >4 GiB; reset; DCBAA; command +
  event rings; event cycle; ERST; scratchpad; root-port reset; Enable Slot;
  Address Device; EP0; Configure Endpoint; interrupt IN endpoint1 (`epid=3`);
  8-byte report posting + re-arm; transfer ring wrap; short-packet;
  keyboard `a` press/release; mouse relative move + button press/release;
  `M6 xhci keyboard OK`, `M6 xhci mouse OK`, `M6 xhci OK`. QEMU
  `qemu-xhci` + `usb-kbd` + `usb-mouse`; `tools/test_xhci.py` uses QMP
  `send-key` + `input-send-event`.
- **Not here**: USB hubs; full USB descriptor parsing; interface matching;
  HID protocol selection (`SET_PROTOCOL`); `SET_IDLE`; keyboard repeat;
  keyboard LEDs; mouse wheel; scroll; extra buttons; mouse acceleration;
  keymap; USB 3; USB suspend; hotplug; interrupts (polled); no MSI;
  no real-hardware test. Console keyboard integration itself is **M8c**
  (boot-protocol keyboard reports feed the console ring); this M6 bullet
  covers what M6 shipped.

### What M7a proves (FalconFS v1 + VFS + mkfs + crash safety)

- **Spec**: `docs/FILESYSTEM.md`.
- **On-disk format**: 512-byte sectors; superblock `FSF1`; append-only log
  records `FLR1` + padded payload + commit `FMC1`; little-endian;
  CRC32 header + payload + committed record; type FILE/DIR/DELETE; seq;
  normalized absolute POSIX-style paths; components ≤63; path ≤479;
  immediate-child listing; no symlinks/permissions/timestamps.
- **Recovery**: replay committed valid records in order; stop at invalid
  incomplete tail; ignore incomplete header/payload/commit; reject corrupted
  committed header/payload/commit + checksums; append reuses invalid tail;
  remount reconstruction; incomplete tail doesn't destroy prior commits.
- **Crash protocol**: payload fully written before commit; record visible
  only after commit; append-only means committed records can't be broken by
  a later partial append; no compaction; no log free-space reuse; no physical
  power-loss cache flush claim.
- **Filesystem**: root `/`; `mkdir`, `create`, write + overwrite shorter /
  longer, read, read_at EOF + across sector boundaries, `stat`, `list`,
  `delete` file + empty dir; reject duplicate create, `DIR` conflicts,
  missing parent, invalid `.`/`..`, empty components, trailing slash,
  relative paths, nonempty-dir delete, file-as-parent; FILE on existing
  file replaces; no `rename`, `truncate` separate, permissions, ownership,
  timestamps, symlinks, hardlinks, attributes; no concurrent writers; one
  mounted FS.
- **VFS**: kernel `vfs_mount/unmount/mkdir/create/write/read/read_at/
  delete/stat/list`. No userland FS syscalls or shell FS commands in M7a.
- **mkfs**: `falconfs_format(device, confirm_erase)`; `tools/
  mkfs_falconfs.py <scratch-image> --confirm-erase`; explicit erase
  required; writes invalid log head; superblock; no partition table. Kernel
  mkfs test requires `FALCON-M6-QEMU-SCRATCH-ONLY` at LBA2 on marked QEMU
  scratch. Host mkfs test uses scratch file under `E:\falconOS-build`. No
  real-disk `mkfs`.
- **Tests**: QEMU scratch on NVMe; `M7 mkfs/vfs/falconfs/crashsafe/core OK`;
  `tools/test_falconfs.py`; `make test-fs-host`; `make test` requires M7a.
- **Safety**: no real disk; scratch marker; no write unless marked. Block
  operations verified on QEMU scratch. Real hardware untested.

### What M7b proves (GPT + ESP installer)

- `tools/installer.py`; `make test-m7b`; `make test-full`.
- Raw scratch `.img` output only; refuses explicit erase without confirmation;
  requires `confirm_erase=True`; refuses `\\.\`, `\\?\`, `\\`, `/dev`,
  block/device/FIFO/socket, directory, root, non-regular output; refuses
  `.iso`, `.qcow2`, `.vmdk`, `.vhd`, `.vhdx`, `.efi`; CLI output `.img`.
- GPT: 512-byte sectors; protective MBR type 0xEE; `EFI PART`; revision
  1.0; header size 92; current + backup LBAs; first/last usable; disk +
  partition GUID; primary entries LBA2 + backup; 128 × 128-byte entries;
  header + entries CRC32; backup header + entries; ESP type GUID
  `C12A7328-F81F-11D2-BA4B-00A0C93EC93B`; partition name `falconOS ESP`;
  partition start LBA 2048; first ESP sector LBA + 1; ESP end; attributes
  zero; no other partitions.
- ESP: prebuilt **FAT16** image from `tools/mkfat.py`; `BOOTX64.EFI` at
  `EFI/BOOT/BOOTX64.EFI`; `FALCON/KERNEL.ELF`; checks FAT signature + FAT16
  label; image copied unmodified into ESP; boot disk path uses `/FALCON`
  kernel location as produced by `mkfat`.
- QEMU test: `test_installer.py`; output `E:\falconOS-build\m7b-installed.
  img`; QEMU q35 + AHCI + scratch disk; **no CD**; `-boot c`; OVMF;
  checks `M3 core OK` + `M4 core OK`; bootloader + kernel loaded; peers
  for M4; **no real disk; no real hardware; no user test on spare drive;
  no in-kernel installer; no OS `flcos` installer command.**
- **Not here**: formatting inside kernel; GPT on real device; `mkfs` FAT
  ESP inside kernel; preserving data; resizing; repartitioning; ESP
  rewriting; UEFI shell; secure boot; signed packages; recovery; backups;
  disk encryption; dual boot; `flcos convert`; FS syscalls.

### What M7c proves (in-OS installer + FAT32 ESP + persistence)

- **Kernel FAT32 writer** (`kernel/fat32.cpp`): 512-byte sectors, 32 reserved
  sectors, two FATs, 1 sector/cluster, root cluster 2, FAT32 label at offset
  82, FSInfo + backup boot sector, media/heads/geometry fields, EBPB; cluster
  count >= 65525 is enforced by the layout (64 MiB ESP at 1 sector/cluster);
  `EFI/BOOT/BOOTX64.EFI` and `FALCON/KERNEL.ELF` written as contiguous
  chains with 8.3 uppercase directory entries and end-of-chain markers.
  This is a **writer only** — there is no FAT32 reader/driver in the kernel.
- **Kernel GPT writer** (`kernel/m7_installer.cpp`): protective MBR, `EFI
  PART` header + 128 entries, primary + backup, CRC32 on header and entries,
  ESP type GUID `C12A7328-F81F-11D2-BA4B-00A0C93EC93B`, FalconFS type GUID
  `f41c0d00-4d37-4d37-8000-000000000003`; ESP at LBA 2048 (131072 sectors),
  FalconFS at LBA 133120 (32768 sectors); disk + partition GUIDs fixed.
- **Safety gate**: `m7_installer_install` refuses unless the target disk
  contains `FALCON-M6-QEMU-SCRATCH-ONLY` at LBA2 and the caller passes the
  exact string `ERASE FALCONOS`; a wrong or missing confirmation returns a
  failure without writing. The shell prints a warning and reads the string
  from the user; `install 0 WRONG` is asserted to fail.
- **Partition view**: a block-device wrapper exposes only the chosen GPT
  partition to FalconFS, so the FS sees a partition, not the raw disk.
- **Userland**: syscalls `SYS_INSTALLER 15`, `SYS_FS_MOUNT 16`,
  `SYS_FS_WRITE 17`, `SYS_FS_READ 18`, `SYS_FS_MKDIR 19`, `SYS_FS_LIST 20`;
  shell verbs `install`, `fsmount`, `fswrite`, `fscat`, `fsmkdir`, `fsls`.
  User buffers are range/bounds checked; the string/path copy is bounded.
- **Evidence** (`make test-inos-installer`): phase 1 boots the ISO with one
  marked 256 MiB scratch disk, asserts the missing-confirmation usage text,
  asserts `install 0 WRONG` fails, installs with `ERASE FALCONOS`, mounts,
  `fsmkdir /persist`, `fswrite /persist/marker hello-m7-persist`. Host side
  re-reads the image and checks the GPT header CRC + entry count/size, the
  ESP boot sector (`FAT32`, hidden sectors, geometry, >= 65525 clusters),
  the FAT head (media + EOC), the root directory entries `EFI`/`FALCON`, and
  the FalconFS superblock magic `FSF1` at the partition start. Phase 2 boots
  the **same image with no CD** (`-boot c`), asserts the bootloader + kernel
  came from the installed FAT32 ESP, remounts FalconFS, and reads the marker
  back (`hello-m7-persist`), proving both the boot files and the data
  partition survive a reboot.
- **Not here**: FAT32 read/update after install; FS size/geometry choices;
  multiple ESPs; preserving an existing disk; GPT on a real device; a
  confirmed real-disk install; FS compaction; power-loss testing on real
  media; UEFI Secure Boot.

### What M8 proves (TLS 1.3 + signed packages)

- **Crypto** (`kernel/crypto.{h,cpp}`, `tools/test_crypto_host.cpp`): SHA-256,
  SHA-512, HMAC-SHA256, HKDF-Extract/Expand, ChaCha20-Poly1305 (RFC 8439
  AEAD), X25519 (RFC 7748), and pure Ed25519 verification (RFC 8032). The host
  test checks known-answer vectors for every primitive, AEAD tag tamper
  rejection, X25519 agreement, and Ed25519 signature/wrong-message
  rejection. `make test-crypto-host`.
- **TLS 1.3 client** (`kernel/tls.{h,cpp}`): ClientHello with SNI
  `falcon.test`, one cipher suite `0x1303`, one X25519 key share, and the
  Ed25519 signature algorithm. Parses ServerHello, ignores compatibility
  ChangeCipherSpec, derives handshake/application secrets with the RFC 8446
  key schedule, verifies the server certificate signature against the pinned
  Ed25519 key, verifies CertificateVerify over the transcript, verifies the
  server Finished HMAC, sends the client Finished, and exchanges encrypted
  application records with per-record sequence numbers. One connection at a
  time; static buffers; no session cache. `tools/test_tls.py` exercises the
  same code against the Python TLS server over host sockets.
- **Pinning model**: `kernel/m8_selftest.cpp` compiles in the test key from
  `tools/falcon_crypto.py` (`8734cc1e...`). The test certificate is
  self-signed, so the pinned key also verifies CertificateVerify (the leaf key
  is extracted from the SPKI). A real deployment needs a trust store, chain
  validation, hostname matching, and a clock; none of those exist yet.
- **Signed package v1** (`kernel/m8_package.{h,cpp}`): magic `PKG1`, version,
  name length, payload length, and a 64-byte Ed25519 signature over the
  header + name + payload. The verifier checks exact length, bounds, a safe
  file name, and the signature before exposing the payload.
- **Installer behavior**: the M8 self-test fetches the package over TLS,
  verifies it, applies four negative tests (tampered payload, bad magic,
  truncated header, truncated package), installs the good payload as
  `/packages/m8.txt` in FalconFS, and reads it back. `M8 tls OK`,
  `M8 package OK`, `M8 core OK` are required by `tools/test_iso.py` on both
  boot paths.
- **Test endpoint**: `tools/tls_test_server.py` is a local Python `ssl`
  TLS 1.3 server with `OP_NO_TICKET`, the deterministic self-signed Ed25519
  certificate (`CN=falcon.test`, SAN `falcon.test`/`10.0.2.2`), and a signed
  package. QEMU slirp maps `10.0.2.2:8443` to host loopback; the server logs
  `TLSv1.3 TLS_CHACHA20_POLY1305_SHA256`.
- **Safety**: the test still requires the marked QEMU scratch disk and M7's
  authorization; no real disk or real site is accessed. **No real CA, no
  real certificate, no real HTTPS server, no real package repository, and no
  real hardware were tested.**
- **Not here**: AES-GCM, TLS 1.2, PSK/resumption/0-RTT, HelloRetryRequest,
  multiple key shares/groups, RSA/ECDSA certificates, certificate chains,
  OCSP/CRL, hostname verification beyond SNI, validity dates, client auth,
  key rotation/revocation, streaming large packages, package dependencies,
  and a userland package command.

## Network evidence (DHCP / DNS / TCP)

All of this is QEMU `-netdev user` (slirp) + the emulated Intel `e1000`;
nothing here was observed on real hardware. The automated harness starts two
host peers on loopback: DNS on `127.0.0.1:53`, a TCP echo server on
`127.0.0.1:7`, and the M8 TLS package server on `127.0.0.1:8443`. Slirp maps
guest destinations in `10.0.2.0/24` to the host, except the nameserver
`10.0.2.3`, so the guest reaches the peers at `10.0.2.2`.

| Claim | What the code actually does | What the test asserts |
|---|---|---|
| DHCP | Real DISCOVER -> OFFER -> REQUEST -> ACK; parses options 1 (mask), 3 (gateway), 6 (DNS), 51 (lease), 54 (server) | `M4 dhcp OK ip=10.0.2.15 mask=255.255.255.0 gw=10.0.2.2 dns=10.0.2.3` |
| DNS | Builds an A query for `falcon.test`, sends over UDP to the DHCP-provided server, parses the A record | `M4 dns OK falcon.test=10.0.2.42` (host responder answers `10.0.2.42`) |
| TCP | Handshake, `PSH|ACK` data exchange, byte-exact payload, FIN/ACK; minimal congestion/retransmit | `M4 tcp OK echo=falcon-m4` (host echo server) |
| ARP/ICMP | Gateway MAC resolution, echo request/reply | `M4 arp OK gw=10.0.2.2`, `M4 icmp OK gw=10.0.2.2` |
| TLS 1.3 | X25519 + ChaCha20-Poly1305 + Ed25519 CertificateVerify, pinned certificate, encrypted package exchange | `M8 tls OK suite=chacha20-poly1305`, `M8 package OK`, `M8 core OK`; server logs `TLSv1.3 TLS_CHACHA20_POLY1305_SHA256` |

The same markers are required on both the CD and USB boot paths
(`tools/test_iso.py` `MARKERS`), so a regression in any of these fails the
build. **Not proven**: RTL8168 or any real NIC, Wi-Fi, DHCP renewal, IPv6,
UDP beyond DNS, inbound TCP, full TCP retransmit/congestion, fragmentation,
or DNS over a real network.

## `flcos convert` (planned, not implemented)

`flcos convert path/to/app.exe /path/to/out/` is a requested command and is
**not implemented**. A `.exe` is compiled machine code, not source, so it is
not literally recompiled. The planned and documented design
(`docs/ROADMAP.md`, `docs/COMPATIBILITY.md`) is:

1. Parse the PE32/PE32+ headers, architecture, subsystem, and import table.
2. Copy the image into a falconOS executable container and rewrite import
   references to the Win32 shim, or emit a manifest the runtime PE loader
   uses.
3. Check every imported DLL/symbol against the implemented Win32 surface;
   unsupported imports fail the conversion with an explicit list, never a
   silent success.
4. At runtime, `kernel32`/`user32`/`gdi32`/`advapi32`/COM/registry calls are
   served by the Windows compatibility layer on falconOS syscalls and the
   GUI.

Where source is available the honest alternative is a normal port against
falconOS headers. `flcos convert` cannot recover source from a binary, and
there is no PE loader or Win32 layer yet, so the command is a documented
future tool, not a stub that pretends to work.

## Honest scope (carried + new)

- M3/M3b: BSP-only scheduling; no per-CPU run queues; shared TSS; no
  IST; identity map 4 GiB shared; kernel heap 4 MiB; scheduler fixed
  32 KiB kernel stacks with no guard page; no per-process memory teardown;
  no user namespace for kernel.
- M4: polled e1000 only; no virtio-net; no RTL8168; no MSI/MSI-X; no NIC
  interrupts; IPv4 only; no fragmentation/reassembly; no IP options;
  minimal TCP retransmit only in the M4 test; no TCP full close/retransmit
  timers/congestion; DHCP no renewal/rebinding; no Wi-Fi; QEMU-only
  evidence.
- M5 additions are intentionally minimal; see lists above.
- M8: one TLS 1.3 cipher suite (ChaCha20-Poly1305), one group (X25519), one
  signature algorithm (Ed25519), one pinned key; no certificate chain, name,
  or validity validation; no clock; no revocation; no client certificates;
  no resumption/0-RTT; no HelloRetryRequest; no AES-GCM; no TLS 1.2; no
  system trust store; no CSPRNG (timer/PRNG mix); one connection at a time;
  fixed-size buffers; no streaming/chunked package repository.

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
make test   # QEMU -smp 4 CD + USB; all M3/M3b/M4/M5/M6/M7a markers
make test-xhci  # QEMU xHCI keyboard + mouse HID injection
make live       # safe live image (falcon-live.iso) with FALCON/LIVE
make test-live  # M8c framebuffer + keyboard + live-mode + no-write checks
make test-fs-host  # FalconFS host-side format/recovery tests
make test-m7b  # host GPT/FAT16 ESP installer + installed-disk boot
make test-inos-installer  # in-OS install -> FAT32 ESP -> FalconFS -> reboot
make test-m8  # TLS 1.3 + signed package (CD case)
make test-crypto-host  # RFC/host vectors for the M8 primitives
make test-tls-host  # host-socket TLS 1.3 + package signature test
make test-full  # test + test-xhci + test-live + test-fs-host + test-m7b + test-inos-installer + test-crypto-host + test-tls-host
make run    # interactive serial console + e1000
make clean
```

## What is intentionally not here yet

- **Userland FS**: only the installer demo verbs `fsmount`, `fswrite`,
  `fscat`, `fsmkdir`, `fsls` exist. There is no general `open`, `close`,
  `read`, `write` on files, no `exec` from storage, `unlink`, `rename`,
  `stat`, FD table, or directory stream. Kernel VFS exists; a POSIX-shaped
  userland FS API is a later checkpoint.
- **M7 hardening**: the in-kernel installer exists but only on QEMU scratch
  media with a typed confirmation; no confirmed real-disk install; no spare
  drive user test; no FAT32 read/update after format; no power-loss physical
  cache test; no FS compaction; no full POSIX FS.
- **TLS/packages**: the M8 client authenticates exactly one pinned Ed25519
  key and does not validate chains, hostnames, or validity dates; it is not
  a drop-in HTTPS client for the public web. Packages have no repository,
  dependency, version, rollback, or signature-key rotation story yet.
- `flcos convert`: documented future tool; no PE loader, no Win32 layer, not
  implemented.
- NVMe + AHCI real-hardware verification; MSI/MSI-X.
- xHCI real-hardware; full HID protocol; keyboard repeat/LEDs; extended
  navigation keys in the shell; mouse wheel. (Console keyboard + PS/2 +
  xHCI boot keyboard shipped in M8c.)
- Sockets beyond minimal TCP; `poll` full readiness; nonblocking I/O;
  UDP/listen/accept; DNS userland helper.
- Full POSIX, Linux ABI, Win32, GUI, browser.
- Per-process isolation hardening, NX, user/kernel hardened page
  permissions checks, signals, per-process cleanup, capabilities.
- Cross-CPU scheduling, per-CPU run queues.
- Real-hardware test; RTL8168, virtio-net, Wi-Fi.

## Not tested (explicit)

- **Real hardware**: the i5-8400 / B360M / GTX 1050 Ti / Samsung 980 NVMe /
  Realtek 8168 / Intel AX200 target has never run this code. Everything in
  this file is QEMU + OVMF evidence.
- **Real disks**: no real disk was read or written. Every storage test uses
  marked scratch image files under `E:\falconOS-build`.
- **User spare-drive install**: the user-run real-disk procedure has not
  been performed.
- **Power loss**: no physical power-cut test; only simulated invalid log
  tails.
- **Firmware**: OVMF only; no test on the real motherboard firmware, no
  Secure Boot, no Fast Boot/CSM variations.
- **xHCI**: QEMU `qemu-xhci` only; no real USB controller, hubs. Console
  keyboard in M8c uses QEMU `usb-kbd`; no real USB keyboard tested.
- **Reduced configurations**: the in-OS installer test runs `-smp 1` with
  only AHCI and no NVMe/xHCI (so it prints the expected `M6 FAIL no NVMe`
  and `M6 FAIL no xHCI`); the main CD/USB test covers the fuller config.
- **Networking**: QEMU slirp + emulated e1000 only; no RTL8168, no Wi-Fi, no
  real DHCP/DNS server, no IPv6.
- **TLS/packages**: the M8 server and package are local test fixtures with a
  deterministic self-signed Ed25519 certificate; no public CA, no real HTTPS
  site, no certificate chain, no clock/validity check, no revocation, no real
  package repository, and no real-hardware TLS test.

## Next

**M8 closed in QEMU scope.** The kernel can complete a TLS 1.3 handshake
against a pinned Ed25519 server, verify the server Finished and Ed25519
CertificateVerify, exchange encrypted application data, verify a signed
`PKG1` package, reject tampered/truncated copies, and install the payload
into FalconFS. The crypto primitives have host RFC vectors; both CD and USB
boot paths require the M8 markers. A real trust store, certificate chains,
hostname/validity checks, a CSPRNG, real-CA/real-site testing, and real
hardware remain open.

**M8c closed in QEMU scope.** Live console + safe live USB:
framebuffer text output, PS/2 + USB keyboard input, `\FALCON\LIVE` safe
mode that skips network/scratch-write tests and never installs; live USB
image `falcon-live.iso`. **No real laptop test; no writes to internal
drives; Secure Boot off; full keyboard/HID scope remains open.**

**Roadmap next: M9 Wi-Fi (many cards; AX200 in QEMU first where possible;
real-hardware verification).** Also still open from earlier milestones:
a POSIX-shaped userland FS API, real-hardware verification, installer
hardening, and FS compaction.
