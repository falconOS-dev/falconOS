#pragma once

#include "bootinfo.h"

// Realtek RTL8852B firmware file parsing (M9 stage 4a).  No hardware access:
// this is pure data handling and is tested on the host against the real file.
//
// The file is a container ("mfw") of firmware images, one per chip revision
// and kind.  An image has a small header listing its sections; each section
// is a block to be written to a given address inside the chip.  Layout and
// selection rules follow the Linux rtw89 driver (fw.c / fw.h, BSD-3-Clause
// option; see third_party/rtw89/NOTICE.md).

constexpr U32 kRtw89FwTypeNormal = 1;
constexpr U32 kRtw89FwTypeNormalCe = 5;
constexpr U32 kRtw89FwMaxSections = 10;
constexpr U32 kRtw89FwSectionTypeSecurity = 9;
constexpr U32 kRtw89FwChecksumLen = 8;
constexpr U32 kRtw89FwSecuritySigLen = 512;
constexpr U32 kRtw89FwPartSize = 2020;     // bytes per download packet (AX)

struct Rtw89FwSection {
    U32 type;
    U32 len;          // bytes to download (includes the 8-byte checksum if any)
    U32 dladdr;       // chip address, top three bits cleared
    bool has_checksum;
    bool redl;
    U32 mssc;         // security signatures following a security section
    U32 mssc_len;     // bytes of those signatures (not downloaded)
    const U8* data;
};

struct Rtw89FwImage {
    const U8* data;   // the selected image inside the file
    U32 size;
    U32 type;
    U32 cv;           // chip revision this image is for
    U32 container_images;
    U8 container_ver[4];
    U32 offset;       // of the image inside the file (0 for a legacy file)
    U32 hdr_ver;
    U32 major, minor, sub, index;
    U32 commit;
    U32 year, month, day, hour, minute;
    U32 cmd_ver;
    U32 hdr_len;      // base header + dynamic header
    U32 dynamic_hdr_len;
    U32 base_hdr_len;
    U32 part_size;
    U32 idmem_share_mode;
    U32 section_num;
    Rtw89FwSection sections[kRtw89FwMaxSections];
};

// Pick the image for `chip_cv`: the CE build if the file has one, else the
// normal build; within a type, the highest revision not above `chip_cv`.
// Returns false with a static message in *error.
bool rtw89_fw_select(const U8* file, U32 file_size, U32 chip_cv,
                     Rtw89FwImage* out, const char** error);

// Parse one image's header (version 0 headers only).
bool rtw89_fw_parse_image(const U8* data, U32 size, Rtw89FwImage* out,
                          const char** error);

// Sum of the bytes that will be downloaded across all sections.
U32 rtw89_fw_download_bytes(const Rtw89FwImage& image);

// 32-bit FNV-1a, for matching a loaded file against the original.
U32 rtw89_fw_fnv1a(const U8* data, U32 size);
