#include "m8_selftest.h"

#include "block.h"
#include "heap.h"
#include "io.h"
#include "lib.h"
#include "m7_selftest.h"
#include "m8_package.h"
#include "net.h"
#include "nvme.h"
#include "tls.h"
#include "vfs.h"

namespace {

constexpr U16 kTlsTestPort = 8443;
constexpr U32 kPackageBufferSize = 8192;

// Deterministic test key from tools/falcon_crypto.py.  This is the only
// trusted key in M8: certificate chains, names, and validity dates are not
// implemented yet.
const U8 kPinnedTestKey[32] = {
    0x87, 0x34, 0xCC, 0x1E, 0x64, 0x67, 0x65, 0x31,
    0xC3, 0x1D, 0xB6, 0x5D, 0x5C, 0xD9, 0x88, 0x56,
    0xCF, 0xC6, 0x9F, 0x85, 0xF9, 0xB6, 0x62, 0x0F,
    0x32, 0x6B, 0xE7, 0x62, 0x57, 0xD2, 0x76, 0x22,
};

int failures = 0;
U8 package_buffer[kPackageBufferSize];
U8 tampered_buffer[kPackageBufferSize];

void check(bool condition, const char* message) {
    if (!condition) {
        serial_write("falconOS: M8 FAIL ");
        serial_write(message);
        serial_write("\n");
        ++failures;
    }
}

U16 load16le(const U8* p) {
    return static_cast<U16>(static_cast<U16>(p[0]) |
                            (static_cast<U16>(p[1]) << 8));
}

U32 load32le(const U8* p) {
    return static_cast<U32>(p[0]) | (static_cast<U32>(p[1]) << 8) |
           (static_cast<U32>(p[2]) << 16) | (static_cast<U32>(p[3]) << 24);
}

// Reads until `want` bytes are buffered or the peer stops sending.
bool read_package(U32 offset, U32 want) {
    U32 total = offset;
    while (total < want) {
        const int count =
            tls::read(package_buffer + total, want - total, 500);
        if (count <= 0) break;
        total += static_cast<U32>(count);
    }
    return total == want;
}

bool install_package(const M8Package& package) {
    if (package.name_length + 11 > 80) return false;
    char path[80];
    const char prefix[] = "/packages/";
    U32 pos = 0;
    while (prefix[pos] != '\0') {
        path[pos] = prefix[pos];
        ++pos;
    }
    for (U32 i = 0; i < package.name_length; ++i) {
        path[pos++] = static_cast<char>(package.name[i]);
    }
    path[pos] = '\0';

    FsStat stat;
    if (!fs_stat("/packages", &stat) || !stat.exists || !stat.is_dir) {
        if (!fs_mkdir("/packages")) return false;
    }
    if (!fs_write_file(path, package.payload, package.payload_length)) {
        return false;
    }
    if (package.payload_length == 0) return true;

    U8* readback = static_cast<U8*>(kmalloc(package.payload_length));
    if (readback == nullptr) return false;
    U32 read_length = 0;
    const bool read_ok =
        fs_read_file(path, readback, package.payload_length, &read_length);
    const bool same = read_ok && read_length == package.payload_length &&
                      memcmp(readback, package.payload, read_length) == 0;
    kfree(readback);
    return same;
}

void test_rejections(const U8* data, U32 length, const U8 pinned[32]) {
    M8Package package;
    memcpy(tampered_buffer, data, length);
    tampered_buffer[length - 1] ^= 0x01;
    check(!m8_package_verify(tampered_buffer, length, pinned, &package),
          "tampered payload accepted");

    memcpy(tampered_buffer, data, length);
    tampered_buffer[0] ^= 0x01;
    check(!m8_package_verify(tampered_buffer, length, pinned, &package),
          "bad magic accepted");

    check(!m8_package_verify(data, 11, pinned, &package),
          "truncated header accepted");
    check(!m8_package_verify(data, length - 1, pinned, &package),
          "truncated package accepted");
}

}  // namespace

void m8_selftest() {
    if (!m7_scratch_authorized()) {
        serial_write("falconOS: M8 scratch refused (M7 did not authorize)\n");
        return;
    }
    BlockDevice* device = block_find("nvme0");
    if (device == nullptr && nvme_init()) device = block_find("nvme0");
    if (device == nullptr) {
        serial_write("falconOS: M8 FAIL no block device\n");
        return;
    }
    if (!fs_mount(device)) {
        serial_write("falconOS: M8 FAIL mount\n");
        return;
    }

    if (!tls::connect(net_gateway_ip(), kTlsTestPort, "falcon.test",
                      kPinnedTestKey)) {
        serial_write("falconOS: M8 FAIL tls ");
        serial_write(tls::last_error());
        serial_write("\n");
        fs_unmount();
        return;
    }
    serial_write("falconOS: M8 tls OK suite=chacha20-poly1305\n");

    const char request[] = "GET /m8.pkg\n";
    if (tls::write(request, sizeof(request) - 1) !=
        static_cast<int>(sizeof(request) - 1)) {
        serial_write("falconOS: M8 FAIL tls write\n");
        tls::close();
        fs_unmount();
        return;
    }

    check(read_package(0, 12), "package header");
    U32 expected = 0;
    if (failures == 0) {
        const U32 name_length = load16le(package_buffer + 6);
        const U32 payload_length = load32le(package_buffer + 8);
        const U64 total = 76ULL + name_length + payload_length;
        if (total > kPackageBufferSize) {
            check(false, "package too large");
            expected = 0;
        } else {
            expected = static_cast<U32>(total);
        }
    }
    check(expected != 0 && read_package(12, expected), "package body");

    M8Package package{};
    if (failures == 0 &&
        !m8_package_verify(package_buffer, expected, kPinnedTestKey,
                           &package)) {
        check(false, "package signature");
    }
    if (failures == 0) {
        serial_write("falconOS: M8 package OK name=");
        for (U32 i = 0; i < package.name_length; ++i) {
            serial_putc(static_cast<char>(package.name[i]));
        }
        serial_write(" payload=");
        serial_write_dec(package.payload_length);
        serial_write("\n");
        test_rejections(package_buffer, expected, kPinnedTestKey);
        check(install_package(package), "install to FalconFS");
    }

    tls::close();
    fs_unmount();

    if (failures == 0) {
        serial_write("falconOS: M8 core OK\n");
    } else {
        serial_write("falconOS: M8 FAILED failures=");
        serial_write_dec(static_cast<U64>(failures));
        serial_write("\n");
    }
}
