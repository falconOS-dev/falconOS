# rtw89 reference data

falconOS's Realtek RTL8852B Wi-Fi support (`kernel/rtw89.cpp` and its
successors) uses facts taken from the Linux `rtw89` driver:

- `drivers/net/wireless/realtek/rtw89/reg.h`: register offsets and bit
  definitions
- `drivers/net/wireless/realtek/rtw89/pci.c`: MMIO BAR number (2)
- `drivers/net/wireless/realtek/rtw89/rtw8852be.c`: PCI device IDs
  (10ec:b852, 10ec:b85b)

These files carry `SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause`,
Copyright (c) Realtek Corporation. falconOS uses them under the
**BSD-3-Clause** option; the license text is in `LICENSE-BSD-3-Clause.txt`.
falconOS is not derived from the GPL-2.0 option of that code.

The rest of the driver is written for falconOS. Where later stages copy
larger tables or constants from rtw89 (for example PHY/RF parameter tables),
each source file says so in its header and lists the upstream file it came
from.

## Firmware

The chip also needs Realtek's firmware image (`rtw89/rtw8852b_fw-2.bin` from
the linux-firmware project). It is a vendor binary, not source, and is **not
stored in this repository**. `tools/fetch_rtw89_fw.py` downloads it and checks
a pinned SHA-256, and `make live` copies it unmodified into the live image as
`\FALCON\RTW8852B.FW` when it is present (`RTW89_FW` in the Makefile).

It is redistributable under Realtek's licence, reproduced in
`LICENCE.rtlwifi_firmware.txt`. In short: unmodified binary redistribution is
allowed provided the notice and disclaimer are reproduced, Realtek's name is
not used to endorse products, and the firmware may not be reverse engineered.
falconOS does not modify the file and does not disassemble it; it only reads
the container and section headers (documented in the rtw89 driver) so it can
send the sections to the chip.
