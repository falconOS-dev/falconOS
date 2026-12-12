#pragma once

#include "bootinfo.h"
#include "textbuf.h"

// Text reports about hardware, used by the shell's `lspci` and `wifi`.
constexpr U32 kDevInfoPci = 1;
constexpr U32 kDevInfoWifi = 2;
constexpr U32 kDevInfoWifiOn = 3;
constexpr U32 kDevInfoWifiOff = 4;
constexpr U32 kDevInfoWifiDma = 5;
constexpr U32 kDevInfoWifiRings = 6;
constexpr U32 kDevInfoWifiFw = 7;

// `request` layout: bits 0-7 topic; bit 8 set = a PCI address follows in
// bits 16-23 (bus), 24-28 (device), 29-31 (function).
void devinfo_report(U64 request, TextBuf& out);
