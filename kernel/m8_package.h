#pragma once

#include "bootinfo.h"

// Falcon signed package v1.
//
//   offset  size  field
//   0       4     magic "PKG1"
//   4       2     version (1, little-endian)
//   6       2     name length (little-endian)
//   8       4     payload length (little-endian)
//   12      64    Ed25519 signature
//   76      ...   name bytes
//   ...     ...   payload bytes
//
// The signature covers the 12-byte header, the name, and the payload (not the
// signature field itself).  Packages are currently trusted only through the
// key compiled into the kernel; there is no key rotation or revocation yet.

struct M8Package {
    const U8* name;
    U32 name_length;
    const U8* payload;
    U32 payload_length;
};

// Verifies structure and signature.  Returns true and fills `out` on success.
bool m8_package_verify(const U8* data, U32 length,
                       const U8 pinned_key[32], M8Package* out);
