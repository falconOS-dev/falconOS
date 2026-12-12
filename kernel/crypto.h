#pragma once

#include "bootinfo.h"

// Minimal, self-contained crypto primitives for M8 (TLS 1.3 + package
// signatures).  Everything here is written from the RFCs; no third-party
// code.  Not constant-time against an attacker who can measure our cache or
// branch behaviour; this is a functional implementation, not a hardened one.

namespace crypto {

struct Sha256Ctx {
    U32 state[8];
    U64 bit_length;
    U8 buffer[64];
    U32 buffer_len;
};

void sha256_init(Sha256Ctx* ctx);
void sha256_update(Sha256Ctx* ctx, const void* data, U32 length);
void sha256_final(Sha256Ctx* ctx, U8 out[32]);
void sha256(const void* data, U32 length, U8 out[32]);

struct Sha512Ctx {
    U64 state[8];
    U64 bit_length;
    U8 buffer[128];
    U32 buffer_len;
};

void sha512_init(Sha512Ctx* ctx);
void sha512_update(Sha512Ctx* ctx, const void* data, U32 length);
void sha512_final(Sha512Ctx* ctx, U8 out[64]);
void sha512(const void* data, U32 length, U8 out[64]);

void hmac_sha256(const U8* key, U32 key_length, const void* data,
                 U32 data_length, U8 out[32]);

void hkdf_extract_sha256(const U8* salt, U32 salt_length, const U8* ikm,
                         U32 ikm_length, U8 prk[32]);
void hkdf_expand_sha256(const U8 prk[32], const U8* info, U32 info_length,
                        U8* out, U32 out_length);

// RFC 8439 AEAD.
bool chacha20_poly1305_encrypt(const U8 key[32], const U8 nonce[12],
                               const U8* aad, U32 aad_length,
                               const U8* plaintext, U32 plaintext_length,
                               U8* ciphertext, U8 tag[16]);
bool chacha20_poly1305_decrypt(const U8 key[32], const U8 nonce[12],
                               const U8* aad, U32 aad_length,
                               const U8* ciphertext, U32 ciphertext_length,
                               const U8 tag[16], U8* plaintext);

// RFC 7748 X25519.
void x25519(U8 out[32], const U8 scalar[32], const U8 point[32]);

// RFC 8032 Ed25519 verification (pure, single signature).
bool ed25519_verify(const U8 public_key[32], const void* message,
                    U32 message_length, const U8 signature[64]);

}  // namespace crypto
