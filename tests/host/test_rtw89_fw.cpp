// Host test for kernel/rtw89_fw.cpp (M9 stage 4a).
//
// Parses the real Realtek firmware file (path in argv[1]; the test is skipped
// if it is not there) and checks the structure against facts read from the
// file independently with Python, then builds damaged files and checks each
// is refused.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "rtw89_fw.h"

namespace {
int g_failures = 0;

void check(bool condition, const char* message) {
    if (!condition) {
        printf("FAIL: %s\n", message);
        ++g_failures;
    }
}

std::vector<U8> read_file(const char* path) {
    std::vector<U8> data;
    FILE* f = fopen(path, "rb");
    if (f == nullptr) return data;
    U8 buffer[65536];
    size_t got;
    while ((got = fread(buffer, 1, sizeof(buffer), f)) > 0) {
        data.insert(data.end(), buffer, buffer + got);
    }
    fclose(f);
    return data;
}

void put32(std::vector<U8>& v, size_t at, U32 value) {
    v[at] = value & 0xFF;
    v[at + 1] = (value >> 8) & 0xFF;
    v[at + 2] = (value >> 16) & 0xFF;
    v[at + 3] = value >> 24;
}

// ---- synthetic firmware -----------------------------------------------------

// A version 0 image: header + `sections` sections of the given sizes.
std::vector<U8> make_image(const std::vector<U32>& lens,
                           const std::vector<U32>& types = {}) {
    const U32 n = static_cast<U32>(lens.size());
    std::vector<U8> v(32 + 16 * n, 0);
    put32(v, 4, 0x01020304);                // version
    put32(v, 8, 0xCAFEF00D);                // commit
    put32(v, 12, 0);                        // hdr ver 0
    put32(v, 16, (7u << 0) | (21u << 8) | (13u << 16) | (45u << 24));
    put32(v, 20, 2025);
    put32(v, 24, n << 8);                   // section count
    put32(v, 28, 3u << 24);                 // command version
    for (U32 i = 0; i < n; ++i) {
        const U32 type = i < types.size() ? types[i] : 0;
        put32(v, 32 + 16 * i + 0, 0x20000000u + i * 0x1000);
        put32(v, 32 + 16 * i + 4, lens[i] | (type << 24));
        v.insert(v.end(), lens[i], static_cast<U8>(0xA0 + i));
    }
    return v;
}

// A container holding (cv, type, image) entries.
struct Entry {
    U8 cv;
    U8 type;
    U8 mp;
    std::vector<U8> image;
};

std::vector<U8> make_container(const std::vector<Entry>& entries) {
    std::vector<U8> v(16 + 16 * entries.size(), 0);
    v[0] = 0xFF;
    v[1] = static_cast<U8>(entries.size());
    v[4] = 0; v[5] = 29; v[6] = 29; v[7] = 19;
    for (size_t i = 0; i < entries.size(); ++i) {
        const size_t at = 16 + 16 * i;
        v[at] = entries[i].cv;
        v[at + 1] = entries[i].type;
        v[at + 2] = entries[i].mp;
        put32(v, at + 4, static_cast<U32>(v.size()));
        put32(v, at + 8, static_cast<U32>(entries[i].image.size()));
        v.insert(v.end(), entries[i].image.begin(), entries[i].image.end());
    }
    return v;
}

bool select(const std::vector<U8>& file, U32 cv, Rtw89FwImage* image,
            const char** error) {
    return rtw89_fw_select(file.data(), static_cast<U32>(file.size()), cv, image,
                           error);
}

void test_synthetic_basic() {
    const std::vector<U8> image = make_image({100, 200, 300});
    Rtw89FwImage parsed;
    const char* error = nullptr;
    memset(&parsed, 0, sizeof(parsed));
    check(rtw89_fw_parse_image(image.data(), static_cast<U32>(image.size()),
                               &parsed, &error),
          "a well-formed image parses");
    check(parsed.section_num == 3, "section count");
    check(parsed.hdr_len == 32 + 48, "header length");
    check(parsed.sections[0].len == 100 && parsed.sections[2].len == 300,
          "section lengths");
    check(parsed.sections[1].dladdr == 0x00001000,
          "download address (top three bits are masked off)");
    check(parsed.sections[2].data == image.data() + 80 + 100 + 200,
          "section data lies where the lengths say");
    check(parsed.major == 4 && parsed.minor == 3 && parsed.sub == 2 &&
              parsed.index == 1,
          "firmware version fields");
    check(parsed.commit == 0xCAFEF00D, "commit id");
    check(parsed.year == 2025 && parsed.month == 7 && parsed.day == 21 &&
              parsed.hour == 13 && parsed.minute == 45,
          "build date");
    check(parsed.cmd_ver == 3, "command version");
    check(rtw89_fw_download_bytes(parsed) == 600, "download byte total");
}

void test_synthetic_dynamic_header() {
    // A dynamic header sits between the section table and the first section.
    std::vector<U8> image = make_image({100});
    const size_t base = image.size() - 100;         // 48
    std::vector<U8> dynamic(16, 0xDD);
    put32(dynamic, 0, 16);                          // its own length
    image.insert(image.begin() + base, dynamic.begin(), dynamic.end());
    put32(image, 28, (3u << 24) | (1u << 16));      // dynamic header present
    put32(image, 12, static_cast<U32>(base + 16) << 16);  // total header length
    Rtw89FwImage parsed;
    const char* error = nullptr;
    memset(&parsed, 0, sizeof(parsed));
    check(rtw89_fw_parse_image(image.data(), static_cast<U32>(image.size()),
                               &parsed, &error),
          "an image with a dynamic header parses");
    check(parsed.hdr_len == base + 16 && parsed.dynamic_hdr_len == 16,
          "dynamic header is part of the header length");
    check(parsed.sections[0].data == image.data() + base + 16,
          "sections start after the dynamic header");

    put32(image, base, 12);                         // wrong self-reported length
    memset(&parsed, 0, sizeof(parsed));
    check(!rtw89_fw_parse_image(image.data(), static_cast<U32>(image.size()),
                                &parsed, &error),
          "a dynamic header with the wrong length is refused");
}

void test_synthetic_checksum_and_security() {
    // checksum flag adds 8 bytes to the section length
    std::vector<U8> image = make_image({100});
    put32(image, 32 + 4, 100u | (1u << 28));
    image.insert(image.end(), 8, 0x55);
    Rtw89FwImage parsed;
    const char* error = nullptr;
    memset(&parsed, 0, sizeof(parsed));
    check(rtw89_fw_parse_image(image.data(), static_cast<U32>(image.size()),
                               &parsed, &error),
          "section with a checksum parses");
    check(parsed.sections[0].len == 108 && parsed.sections[0].has_checksum,
          "checksum is counted in the section length");

    // a security section carries signatures that are skipped, not sent
    std::vector<U8> secure = make_image({64}, {9});
    put32(secure, 32 + 8, 2);               // two signatures
    secure.insert(secure.end(), 2 * 512, 0x77);
    memset(&parsed, 0, sizeof(parsed));
    check(rtw89_fw_parse_image(secure.data(), static_cast<U32>(secure.size()),
                               &parsed, &error),
          "security section with signatures parses");
    check(parsed.sections[0].mssc_len == 1024, "signature bytes are accounted");
    check(rtw89_fw_download_bytes(parsed) == 64,
          "signature bytes are not part of the download");

    // a key-pool (formatted) security section needs secure boot support
    std::vector<U8> formatted = make_image({64}, {9});
    put32(formatted, 32 + 8, 0xFF);
    memset(&parsed, 0, sizeof(parsed));
    check(!rtw89_fw_parse_image(formatted.data(),
                                static_cast<U32>(formatted.size()), &parsed,
                                &error),
          "a key-pool security section is refused");
    check(error != nullptr && strstr(error, "secure boot") != nullptr,
          "refusal names secure boot");
}

void test_synthetic_rejections() {
    const std::vector<U8> good = make_image({100, 200});
    Rtw89FwImage parsed;
    const char* error = nullptr;

    auto parses = [&](const std::vector<U8>& image) {
        memset(&parsed, 0, sizeof(parsed));
        error = nullptr;
        return rtw89_fw_parse_image(image.data(),
                                    static_cast<U32>(image.size()), &parsed,
                                    &error);
    };

    std::vector<U8> v = good;
    v.pop_back();
    check(!parses(v), "one byte missing at the end is refused");
    v = good;
    v.push_back(0);
    check(!parses(v), "one byte too many at the end is refused");
    v = good;
    put32(v, 24, 0);
    check(!parses(v), "zero sections is refused");
    v = good;
    put32(v, 24, 11u << 8);
    check(!parses(v), "more than ten sections is refused");
    v = good;
    put32(v, 24, 40u << 8);
    check(!parses(v), "a section table longer than the data is refused");
    v = good;
    put32(v, 12, 1u << 24);
    check(!parses(v), "header version 1 is refused");
    check(error != nullptr && strstr(error, "version") != nullptr,
          "refusal names the header version");
    v = good;
    put32(v, 32 + 4, 0x00FFFFFF);
    check(!parses(v), "a section longer than the image is refused");
    v.assign(10, 0);
    check(!parses(v), "a truncated header is refused");
    check(!rtw89_fw_parse_image(nullptr, 100, &parsed, &error),
          "null data is refused");
}

void test_synthetic_container() {
    const std::vector<U8> a = make_image({10});
    const std::vector<U8> b = make_image({20});
    const std::vector<U8> c = make_image({30});
    const std::vector<U8> d = make_image({40});
    Rtw89FwImage image;
    const char* error = nullptr;

    // CE images preferred over normal; highest cv not above the chip's
    std::vector<U8> file = make_container({
        {1, 5, 0, a}, {2, 5, 0, b}, {1, 1, 0, c}, {2, 1, 0, d}});
    check(select(file, 2, &image, &error), "container selects an image");
    check(image.type == 5 && image.cv == 2 && image.sections[0].len == 20,
          "chip cv 2 gets the cv-2 CE image");
    check(select(file, 1, &image, &error), "container selects for cv 1");
    check(image.type == 5 && image.cv == 1 && image.sections[0].len == 10,
          "chip cv 1 gets the cv-1 CE image");
    check(select(file, 7, &image, &error), "newer chip revision selects");
    check(image.cv == 2, "a newer chip uses the highest older image");
    check(!select(file, 0, &image, &error),
          "a chip older than every image selects nothing");

    // no CE image: fall back to the normal image
    file = make_container({{1, 1, 0, c}, {2, 1, 0, d}});
    check(select(file, 2, &image, &error), "falls back to a normal image");
    check(image.type == 1 && image.sections[0].len == 40,
          "normal image used when there is no CE image");

    // "mp" images are skipped
    file = make_container({{2, 5, 1, b}, {1, 5, 0, a}});
    check(select(file, 2, &image, &error), "mp image skipped");
    check(image.cv == 1 && image.sections[0].len == 10,
          "an mp image is never selected");

    // unrelated types only
    file = make_container({{1, 3, 0, a}, {2, 255, 0, b}});
    check(!select(file, 2, &image, &error), "no normal or CE image: refused");

    // damaged containers
    file = make_container({{1, 5, 0, a}});
    std::vector<U8> broken = file;
    put32(broken, 16 + 8, 0x7FFFFFFF);
    check(!select(broken, 2, &image, &error), "image size past the file refused");
    broken = file;
    put32(broken, 16 + 4, 0xFFFFFFF0u);
    check(!select(broken, 2, &image, &error), "image offset past the file refused");
    broken = file;
    broken[1] = 0;
    check(!select(broken, 2, &image, &error), "an empty container is refused");
    broken = file;
    broken[1] = 200;
    check(!select(broken, 2, &image, &error), "a cut-off image table is refused");
    broken.assign(8, 0xFF);
    check(!select(broken, 2, &image, &error), "a tiny container is refused");

    // container facts reported
    file = make_container({{1, 5, 0, a}});
    check(select(file, 1, &image, &error), "select again");
    check(image.container_images == 1 && image.container_ver[1] == 29 &&
              image.container_ver[3] == 19,
          "container image count and version are kept");
    check(image.offset == 16 + 16, "offset of the image inside the file");

    // a legacy file (no container) is one normal image
    const std::vector<U8> legacy = make_image({50});
    check(select(legacy, 2, &image, &error), "legacy file selects");
    check(image.type == 1 && image.container_images == 0,
          "legacy file is a single normal image");
}

void test_fnv() {
    const U8 empty[1] = {0};
    check(rtw89_fw_fnv1a(empty, 0) == 2166136261u, "FNV-1a of nothing");
    const U8 a[1] = {'a'};
    check(rtw89_fw_fnv1a(a, 1) == 0xE40C292Cu, "FNV-1a of 'a'");
    const U8 foobar[6] = {'f', 'o', 'o', 'b', 'a', 'r'};
    check(rtw89_fw_fnv1a(foobar, 6) == 0xBF9CF968u, "FNV-1a of 'foobar'");
}

// Facts about rtw8852b_fw-2.bin read independently with Python
// (E:/falconOS-ref/dump_fw.py and a section walker).
void test_real_file(const std::vector<U8>& file) {
    Rtw89FwImage image;
    const char* error = nullptr;

    printf("  real firmware: %zu bytes, fnv1a %08x\n", file.size(),
           rtw89_fw_fnv1a(file.data(), static_cast<U32>(file.size())));

    check(select(file, 2, &image, &error), "real file: selects for cv 2");
    if (error != nullptr) printf("  error: %s\n", error);
    check(image.container_images == 5, "real file: 5 images in the container");
    check(image.type == 5, "real file: CE image selected");
    check(image.cv == 2, "real file: cv-2 image selected");
    check(image.offset == 0xE10C0, "real file: image offset");
    check(image.size == 0x4FD60, "real file: image size");
    check(image.hdr_ver == 0, "real file: header version 0");

    // Values from an independent Python walk of the file (walk_fw.py).
    check(image.hdr_len == 0x90, "real file: header length 0x90");
    check(image.dynamic_hdr_len == 64, "real file: 64-byte dynamic header");
    check(image.section_num == 3, "real file: three sections");
    check(image.major == 0 && image.minor == 29 && image.sub == 29 &&
              image.index == 19,
          "real file: firmware version 0.29.29.19");
    check(image.commit == 0xB65396DFu, "real file: commit id");
    check(image.year == 2026 && image.month == 9 && image.day == 21 &&
              image.hour == 15 && image.minute == 23,
          "real file: build date");
    check(image.sections[0].type == 2 && image.sections[0].dladdr == 0x18970000 &&
              image.sections[0].len == 0x4C0A0 &&
              image.sections[0].data == image.data + 0x90,
          "real file: section 0 (main code)");
    check(image.sections[1].type == 1 && image.sections[1].dladdr == 0x18E12400 &&
              image.sections[1].len == 0x3430 &&
              image.sections[1].data == image.data + 0x4C130,
          "real file: section 1");
    check(image.sections[2].type == 9 && image.sections[2].dladdr == 0x18E11920 &&
              image.sections[2].len == 0x800 && image.sections[2].mssc == 0 &&
              image.sections[2].data == image.data + 0x4F560,
          "real file: section 2 (security)");
    check(rtw89_fw_download_bytes(image) == 0x4C0A0 + 0x3430 + 0x800,
          "real file: download byte total");

    // every section of the image must be accounted for exactly
    U64 total = image.hdr_len;
    for (U32 i = 0; i < image.section_num; ++i) {
        total += image.sections[i].len + image.sections[i].mssc_len;
    }
    check(total == image.size, "real file: header + sections add up to the image");
    check(image.section_num >= 1 && image.section_num <= kRtw89FwMaxSections,
          "real file: plausible section count");
    for (U32 i = 0; i < image.section_num; ++i) {
        check(image.sections[i].data >= image.data &&
                  image.sections[i].data + image.sections[i].len <=
                      image.data + image.size,
              "real file: section lies inside the image");
        check(image.sections[i].dladdr < 0x20000000u,
              "real file: download address is within the chip's range");
    }

    // report for the log, compared against the Python walk by the Makefile
    printf("  fw %u.%u.%u.%u commit %08x built %u-%02u-%02u %02u:%02u cmd %u\n",
           image.major, image.minor, image.sub, image.index, image.commit,
           image.year, image.month, image.day, image.hour, image.minute,
           image.cmd_ver);
    for (U32 i = 0; i < image.section_num; ++i) {
        printf("  section %u: type %u addr %08x len %06x%s%s mssc %u\n", i,
               image.sections[i].type, image.sections[i].dladdr,
               image.sections[i].len, image.sections[i].has_checksum ? " chk" : "",
               image.sections[i].redl ? " redl" : "", image.sections[i].mssc);
    }

    // cv 1 must pick the other CE image; cv 0 has nothing
    check(select(file, 1, &image, &error), "real file: selects for cv 1");
    check(image.cv == 1 && image.offset == 0xD370 && image.size == 0x4FDA8,
          "real file: cv 1 image");
    check(image.sections[0].len == 0x4C0A8 && image.sections[1].len == 0x3470,
          "real file: cv 1 section sizes differ from cv 2 as Python found");
    check(!select(file, 0, &image, &error), "real file: cv 0 has no image");

    // flipping a byte in the section table must make the real file fail
    std::vector<U8> damaged = file;
    const size_t hdr = 0xE10C0 + 24;        // w6 of the cv-2 CE image
    damaged[hdr + 1] ^= 0x01;               // changes the section count
    check(!select(damaged, 2, &image, &error),
          "real file: a damaged header is refused");
}
}  // namespace

int main(int argc, char** argv) {
    test_synthetic_basic();
    test_synthetic_dynamic_header();
    test_synthetic_checksum_and_security();
    test_synthetic_rejections();
    test_synthetic_container();
    test_fnv();

    bool real = false;
    if (argc > 1) {
        const std::vector<U8> file = read_file(argv[1]);
        if (!file.empty()) {
            real = true;
            test_real_file(file);
        } else {
            printf("  (real firmware not found at %s: skipping those checks)\n",
                   argv[1]);
        }
    }

    if (g_failures != 0) {
        printf("test_rtw89_fw: FAIL (%d)\n", g_failures);
        return 1;
    }
    printf("test_rtw89_fw: PASS (synthetic files%s)\n",
           real ? " + the real firmware" : ", real firmware skipped");
    return 0;
}
