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

The chip also needs Realtek's firmware image (`rtw89/rtw8852b_fw.bin` from
the linux-firmware project, redistributable under Realtek's firmware
license). It is a vendor binary, not source, and is loaded by the driver at
runtime. It is added in a later stage.
