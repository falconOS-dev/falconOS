#pragma once

#include "bootinfo.h"
#include "textbuf.h"

// Realtek RTL8852B PCIe Wi-Fi (rtw89 family).  See rtw89.cpp.
bool rtw89_is_supported_id(U16 vendor, U16 device);

struct PciAddress;

// Stage 1: read-only detection and inspection, written as text.  With
// `manual` set, inspects that PCI address instead of searching by ID.
void rtw89_report(TextBuf& out, const PciAddress* manual);

// Stage 2: power the MAC on or off.  Writes to the chip, so it only acts on a
// device with a known RTL8852B PCI ID.
void rtw89_power_command(bool on, TextBuf& out);

// Stage 3a: DMA / packet-memory / flow-control pre-init (register work only;
// DMA stays stopped).  Requires 'wifi on' first.
void rtw89_dma_command(TextBuf& out);

// Stage 3b: allocate DMA descriptor rings and start DMA with only the firmware
// command channel running.  Requires 'wifi on' and 'wifi dma'.
void rtw89_rings_command(TextBuf& out);

// Stage 4a: the firmware file the bootloader loaded.  Hand over its address
// (zero when there is none); wifi fw parses it and reports.  Read-only.
void rtw89_set_firmware(U64 physical, U64 size);
void rtw89_fw_command(TextBuf& out);
