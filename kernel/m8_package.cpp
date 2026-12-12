#include "m8_package.h"

#include "crypto.h"
#include "heap.h"
#include "lib.h"

namespace {

constexpr U32 kHeaderSize = 12;
constexpr U32 kSignatureSize = 64;
constexpr U32 kFixedSize = kHeaderSize + kSignatureSize;

U16 load16le(const U8* p) {
    return static_cast<U16>(static_cast<U16>(p[0]) |
                            (static_cast<U16>(p[1]) << 8));
}

U32 load32le(const U8* p) {
    return static_cast<U32>(p[0]) | (static_cast<U32>(p[1]) << 8) |
           (static_cast<U32>(p[2]) << 16) | (static_cast<U32>(p[3]) << 24);
}

bool valid_name(const U8* name, U32 length) {
    if (length == 0 || length > 255) return false;
    for (U32 i = 0; i < length; ++i) {
        const U8 c = name[i];
        if (c == '/' || c == '\\' || c == '\0') return false;
        if (c < 0x20 || c > 0x7E) return false;
    }
    if (name[0] == '.') return false;
    return true;
}

}  // namespace

bool m8_package_verify(const U8* data, U32 length,
                       const U8 pinned_key[32], M8Package* out) {
    if (data == nullptr || out == nullptr) return false;
    if (length < kFixedSize) return false;
    if (memcmp(data, "PKG1", 4) != 0) return false;
    if (load16le(data + 4) != 1) return false;

    const U32 name_length = load16le(data + 6);
    const U32 payload_length = load32le(data + 8);
    if (name_length == 0 || name_length > 255) return false;

    // Guard against overflow in the total-size computation.
    if (payload_length > length) return false;
    const U64 total = static_cast<U64>(kFixedSize) + name_length +
                      payload_length;
    if (total != length) return false;

    const U8* name = data + kFixedSize;
    const U8* payload = name + name_length;
    if (!valid_name(name, name_length)) return false;

    const U32 signed_length = kHeaderSize + name_length + payload_length;
    auto* message = static_cast<U8*>(kmalloc(signed_length));
    if (message == nullptr) return false;
    memcpy(message, data, kHeaderSize);
    memcpy(message + kHeaderSize, name, name_length + payload_length);
    const bool ok = crypto::ed25519_verify(
        pinned_key, message, signed_length, data + kHeaderSize);
    kfree(message);
    if (!ok) return false;

    out->name = name;
    out->name_length = name_length;
    out->payload = payload;
    out->payload_length = payload_length;
    return true;
}
