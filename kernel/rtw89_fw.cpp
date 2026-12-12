// RTL8852B firmware file parsing.  See rtw89_fw.h.
//
// Structures and rules from the Linux rtw89 driver (fw.c, fw.h):
//   struct rtw89_mfw_hdr / rtw89_mfw_info          (container)
//   struct rtw89_fw_hdr / rtw89_fw_hdr_section     (version 0 image header)
//   rtw89_mfw_recognize, rtw89_fw_hdr_parser_v0, rtw89_fw_update_ver_v0
// Copyright (c) Realtek Corporation, BSD-3-Clause option of
// "GPL-2.0 OR BSD-3-Clause".  See third_party/rtw89/NOTICE.md.
//
// Not handled, and refused with a message rather than guessed at: version 1
// image headers, "formatted" security-section key pools (only needed when the
// chip runs secure boot), and legacy files for the CE image type.

#include "rtw89_fw.h"

namespace {
constexpr U8 kMfwSig = 0xFF;
constexpr U32 kMfwHeaderBytes = 16;     // sig, count, pad, version, pad
constexpr U32 kMfwInfoBytes = 16;       // per image

constexpr U32 kFwHdrBytes = 32;         // w0..w7
constexpr U32 kFwSectionBytes = 16;     // w0..w3

U32 le32(const U8* p) {
    return static_cast<U32>(p[0]) | (static_cast<U32>(p[1]) << 8) |
           (static_cast<U32>(p[2]) << 16) | (static_cast<U32>(p[3]) << 24);
}

bool fail(const char** error, const char* message) {
    if (error != nullptr) *error = message;
    return false;
}

void clear(Rtw89FwImage* image) {
    U8* bytes = reinterpret_cast<U8*>(image);
    for (U32 i = 0; i < sizeof(*image); ++i) bytes[i] = 0;
}

// One container search: highest cv <= chip_cv, not a "mp" image.
bool find_in_container(const U8* file, U32 size, U32 type, U32 chip_cv,
                       U32* offset, U32* length, U32* cv_out,
                       const char** error) {
    if (size < kMfwHeaderBytes) return fail(error, "firmware file too small");
    const U32 count = file[1];
    if (count == 0) return fail(error, "firmware container lists no images");
    const U64 table_end =
        static_cast<U64>(kMfwHeaderBytes) + static_cast<U64>(count) * kMfwInfoBytes;
    if (table_end > size) return fail(error, "firmware container table is cut off");

    bool found = false;
    U32 best_cv = 0;
    for (U32 i = 0; i < count; ++i) {
        const U8* entry = file + kMfwHeaderBytes + i * kMfwInfoBytes;
        const U32 entry_cv = entry[0];
        const U32 entry_type = entry[1];
        const U32 entry_mp = entry[2];
        if (entry_type != type) continue;
        if (entry_cv > chip_cv || entry_mp != 0) continue;
        if (!found || entry_cv > best_cv) {
            found = true;
            best_cv = entry_cv;
            *offset = le32(entry + 4);
            *length = le32(entry + 8);
        }
    }
    if (!found) return fail(error, "no firmware image for this chip revision");
    if (static_cast<U64>(*offset) + *length > size) {
        return fail(error, "firmware image lies outside the file");
    }
    *cv_out = best_cv;
    return true;
}
}  // namespace

U32 rtw89_fw_fnv1a(const U8* data, U32 size) {
    U32 hash = 2166136261u;
    for (U32 i = 0; i < size; ++i) {
        hash ^= data[i];
        hash *= 16777619u;
    }
    return hash;
}

bool rtw89_fw_parse_image(const U8* data, U32 size, Rtw89FwImage* out,
                          const char** error) {
    if (data == nullptr || out == nullptr) return fail(error, "no firmware data");
    if (size < kFwHdrBytes) return fail(error, "firmware header is cut off");

    const U32 w1 = le32(data + 4);
    const U32 w2 = le32(data + 8);
    const U32 w3 = le32(data + 12);
    const U32 w4 = le32(data + 16);
    const U32 w5 = le32(data + 20);
    const U32 w6 = le32(data + 24);
    const U32 w7 = le32(data + 28);

    out->hdr_ver = w3 >> 24;
    if (out->hdr_ver != 0) {
        return fail(error, "firmware header version is not 0 (unsupported)");
    }

    out->data = data;
    out->size = size;
    out->major = w1 & 0xFF;
    out->minor = (w1 >> 8) & 0xFF;
    out->sub = (w1 >> 16) & 0xFF;
    out->index = (w1 >> 24) & 0xFF;
    out->commit = w2;
    out->month = w4 & 0xFF;
    out->day = (w4 >> 8) & 0xFF;
    out->hour = (w4 >> 16) & 0xFF;
    out->minute = (w4 >> 24) & 0xFF;
    out->year = w5;
    out->cmd_ver = w7 >> 24;

    out->section_num = (w6 >> 8) & 0xFF;
    if (out->section_num == 0 || out->section_num > kRtw89FwMaxSections) {
        return fail(error, "firmware has an invalid number of sections");
    }
    out->base_hdr_len = kFwHdrBytes + out->section_num * kFwSectionBytes;
    if (out->base_hdr_len > size) return fail(error, "firmware section table is cut off");

    const bool dynamic = (w7 & (1u << 16)) != 0;
    out->idmem_share_mode = (w7 >> 18) & 0xF;
    out->part_size = kRtw89FwPartSize;
    if (dynamic) {
        out->hdr_len = (w3 >> 16) & 0xFF;
        if (out->hdr_len < out->base_hdr_len) {
            return fail(error, "firmware dynamic header length is invalid");
        }
        out->dynamic_hdr_len = out->hdr_len - out->base_hdr_len;
        if (static_cast<U64>(out->base_hdr_len) + 4 > size ||
            le32(data + out->base_hdr_len) != out->dynamic_hdr_len) {
            return fail(error, "firmware dynamic header length does not match");
        }
    } else {
        out->hdr_len = out->base_hdr_len;
        out->dynamic_hdr_len = 0;
    }
    if (out->hdr_len > size) return fail(error, "firmware header is cut off");

    U64 cursor = out->hdr_len;
    for (U32 i = 0; i < out->section_num; ++i) {
        const U8* s = data + kFwHdrBytes + i * kFwSectionBytes;
        const U32 s0 = le32(s + 0);
        const U32 s1 = le32(s + 4);
        const U32 s2 = le32(s + 8);
        Rtw89FwSection& section = out->sections[i];

        section.type = (s1 >> 24) & 0xF;
        section.len = s1 & 0xFFFFFF;
        section.has_checksum = (s1 & (1u << 28)) != 0;
        if (section.has_checksum) section.len += kRtw89FwChecksumLen;
        section.redl = (s1 & (1u << 29)) != 0;
        section.dladdr = s0 & 0x1FFFFFFF;
        section.mssc = 0;
        section.mssc_len = 0;
        section.data = nullptr;

        if (section.type == kRtw89FwSectionTypeSecurity) {
            section.mssc = s2;
            if ((s2 & 0xFF) == 0xFF) {
                return fail(error,
                            "firmware security section uses a key pool "
                            "(secure boot; unsupported)");
            }
            section.mssc_len = s2 * kRtw89FwSecuritySigLen;
        }

        if (cursor + section.len + section.mssc_len > size) {
            return fail(error, "a firmware section runs past the end of the image");
        }
        section.data = data + cursor;
        cursor += static_cast<U64>(section.len) + section.mssc_len;
    }

    if (cursor != size) return fail(error, "firmware section sizes do not add up to the image size");
    return true;
}

bool rtw89_fw_select(const U8* file, U32 file_size, U32 chip_cv,
                     Rtw89FwImage* out, const char** error) {
    if (file == nullptr || out == nullptr || file_size == 0) {
        return fail(error, "no firmware file");
    }
    clear(out);

    if (file[0] != kMfwSig) {
        // Legacy file: the whole file is one normal image.
        out->type = kRtw89FwTypeNormal;
        out->container_images = 0;
        out->offset = 0;
        return rtw89_fw_parse_image(file, file_size, out, error);
    }

    out->container_images = file[1];
    for (U32 i = 0; i < 4; ++i) out->container_ver[i] = file[4 + i];

    U32 offset = 0;
    U32 length = 0;
    U32 cv = 0;
    const char* ignored = nullptr;
    U32 type = kRtw89FwTypeNormalCe;      // the 8852B prefers the CE build
    if (!find_in_container(file, file_size, type, chip_cv, &offset, &length, &cv,
                           &ignored)) {
        type = kRtw89FwTypeNormal;
        if (!find_in_container(file, file_size, type, chip_cv, &offset, &length,
                               &cv, error)) {
            return false;
        }
    }

    // Keep the container facts that parse_image() would otherwise clear.
    const U32 images = out->container_images;
    U8 version[4] = {out->container_ver[0], out->container_ver[1],
                     out->container_ver[2], out->container_ver[3]};
    if (!rtw89_fw_parse_image(file + offset, length, out, error)) return false;
    out->container_images = images;
    for (U32 i = 0; i < 4; ++i) out->container_ver[i] = version[i];
    out->type = type;
    out->cv = cv;
    out->offset = offset;
    return true;
}

U32 rtw89_fw_download_bytes(const Rtw89FwImage& image) {
    U32 total = 0;
    for (U32 i = 0; i < image.section_num; ++i) total += image.sections[i].len;
    return total;
}
