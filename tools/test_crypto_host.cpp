// Host-side vector tests for kernel/crypto.cpp.  Built and run by
// tools/test_crypto.py; not part of the freestanding kernel image.

#include <cstdio>
#include <cstring>

#include "crypto.h"

namespace {

int failures = 0;

void expect(bool condition, const char* name) {
    if (!condition) {
        std::printf("crypto FAIL %s\n", name);
        ++failures;
    }
}

int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool from_hex(const char* text, unsigned char* out, unsigned length) {
    if (std::strlen(text) != length * 2) return false;
    for (unsigned i = 0; i < length; ++i) {
        const int hi = hex_nibble(text[i * 2]);
        const int lo = hex_nibble(text[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<unsigned char>((hi << 4) | lo);
    }
    return true;
}

bool equals_hex(const unsigned char* data, unsigned length, const char* hex) {
    unsigned char expected[256];
    if (length > sizeof(expected)) return false;
    if (!from_hex(hex, expected, length)) return false;
    return std::memcmp(data, expected, length) == 0;
}

void test_sha256() {
    unsigned char digest[32];
    crypto::sha256("abc", 3, digest);
    expect(equals_hex(digest, 32,
                      "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff6"
                      "1f20015ad"),
           "sha256 abc");

    crypto::Sha256Ctx ctx;
    crypto::sha256_init(&ctx);
    crypto::sha256_update(&ctx, "a", 1);
    crypto::sha256_update(&ctx, "bc", 2);
    crypto::sha256_final(&ctx, digest);
    expect(equals_hex(digest, 32,
                      "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff6"
                      "1f20015ad"),
           "sha256 streaming");
}

void test_sha512() {
    unsigned char digest[64];
    crypto::sha512("abc", 3, digest);
    expect(equals_hex(digest, 64,
                      "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee"
                      "64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e"
                      "2a9ac94fa54ca49f"),
           "sha512 abc");
}

void test_hmac() {
    unsigned char key[20];
    std::memset(key, 0x0b, sizeof(key));
    unsigned char mac[32];
    crypto::hmac_sha256(key, sizeof(key), "Hi There", 8, mac);
    expect(equals_hex(mac, 32,
                      "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376"
                      "c2e32cff7"),
           "hmac sha256 rfc4231");
}

void test_hkdf() {
    unsigned char ikm[22];
    std::memset(ikm, 0x0b, sizeof(ikm));
    const unsigned char salt[13] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
                                    0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c};
    const unsigned char info[10] = {0xf0, 0xf1, 0xf2, 0xf3, 0xf4,
                                    0xf5, 0xf6, 0xf7, 0xf8, 0xf9};
    unsigned char prk[32];
    crypto::hkdf_extract_sha256(salt, sizeof(salt), ikm, sizeof(ikm), prk);
    expect(equals_hex(prk, 32,
                      "077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844a"
                      "d7c2b3e5"),
           "hkdf extract");
    unsigned char okm[42];
    crypto::hkdf_expand_sha256(prk, info, sizeof(info), okm, sizeof(okm));
    expect(equals_hex(okm, 42,
                      "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56"
                      "ecc4c5bf34007208d5b887185865"),
           "hkdf expand");
}

void test_aead() {
    unsigned char key[32];
    unsigned char nonce[12];
    unsigned char aad[12];
    unsigned char tag[16];
    expect(from_hex("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d"
                    "9e9f",
                    key, sizeof(key)),
           "aead key");
    expect(from_hex("070000004041424344454647", nonce, sizeof(nonce)),
           "aead nonce");
    expect(from_hex("50515253c0c1c2c3c4c5c6c7", aad, sizeof(aad)),
           "aead aad");
    const char* plaintext =
        "Ladies and Gentlemen of the class of '99: If I could offer you only "
        "one tip for the future, sunscreen would be it.";
    const unsigned length = static_cast<unsigned>(std::strlen(plaintext));
    unsigned char ciphertext[256];
    expect(crypto::chacha20_poly1305_encrypt(
               key, nonce, aad, sizeof(aad),
               reinterpret_cast<const unsigned char*>(plaintext), length,
               ciphertext, tag),
           "aead encrypt returns");
    expect(equals_hex(ciphertext, length,
                      "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a7"
                      "36ee62d63dbea45e8ca9671282fafb69da92728b1a71de0a9e060b29"
                      "05d6a5b67ecd3b3692ddbd7f2d778b8c9803aee328091b58fab324e4"
                      "fad675945585808b4831d7bc3ff4def08e4b7a9de576d26586cec64b"
                      "6116"),
           "aead ciphertext");
    expect(equals_hex(tag, 16, "1ae10b594f09e26a7e902ecbd0600691"),
           "aead tag");

    unsigned char recovered[256];
    expect(crypto::chacha20_poly1305_decrypt(key, nonce, aad, sizeof(aad),
                                             ciphertext, length, tag,
                                             recovered),
           "aead decrypt ok");
    expect(std::memcmp(recovered, plaintext, length) == 0, "aead plaintext");

    tag[0] ^= 0x01;
    expect(!crypto::chacha20_poly1305_decrypt(key, nonce, aad, sizeof(aad),
                                              ciphertext, length, tag,
                                              recovered),
           "aead tamper rejected");
}

void test_x25519() {
    unsigned char scalar[32];
    unsigned char point[32];
    unsigned char shared[32];
    expect(from_hex("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba4"
                    "49ac4",
                    scalar, sizeof(scalar)),
           "x25519 scalar");
    expect(from_hex("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d"
                    "0ab1c4c",
                    point, sizeof(point)),
           "x25519 point");
    crypto::x25519(shared, scalar, point);
    expect(equals_hex(shared, 32,
                      "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b40755"
                      "77a28552"),
           "x25519 rfc7748 vector");

    unsigned char alice_priv[32], alice_pub[32];
    unsigned char bob_priv[32], bob_pub[32];
    expect(from_hex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51d"
                    "b92c2a",
                    alice_priv, sizeof(alice_priv)),
           "alice priv");
    expect(from_hex("8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa"
                    "9b4e6a",
                    alice_pub, sizeof(alice_pub)),
           "alice pub");
    expect(from_hex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff"
                    "88e0eb",
                    bob_priv, sizeof(bob_priv)),
           "bob priv");
    expect(from_hex("de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f"
                    "882b4f",
                    bob_pub, sizeof(bob_pub)),
           "bob pub");

    unsigned char a[32], b[32];
    crypto::x25519(a, alice_priv, bob_pub);
    crypto::x25519(b, bob_priv, alice_pub);
    expect(std::memcmp(a, b, 32) == 0, "x25519 shared agrees");
    expect(equals_hex(a, 32,
                      "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c"
                      "1e161742"),
           "x25519 shared vector");
}

void test_ed25519() {
    unsigned char public_key[32];
    unsigned char signature[64];
    expect(from_hex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707"
                    "511a",
                    public_key, sizeof(public_key)),
           "ed25519 pub 1");
    expect(from_hex("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e0652249"
                    "01555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe2465514143"
                    "8e7a100b",
                    signature, sizeof(signature)),
           "ed25519 sig 1");
    expect(crypto::ed25519_verify(public_key, "", 0, signature),
           "ed25519 rfc8032 test1");
    signature[0] ^= 0x01;
    expect(!crypto::ed25519_verify(public_key, "", 0, signature),
           "ed25519 tamper rejected");

    expect(from_hex("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4"
                    "660c",
                    public_key, sizeof(public_key)),
           "ed25519 pub 2");
    expect(from_hex("92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223eb"
                    "db69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d"
                    "291612bb0c00",
                    signature, sizeof(signature)),
           "ed25519 sig 2");
    const unsigned char message = 0x72;
    expect(crypto::ed25519_verify(public_key, &message, 1, signature),
           "ed25519 rfc8032 test2");
    const unsigned char other = 0x73;
    expect(!crypto::ed25519_verify(public_key, &other, 1, signature),
           "ed25519 wrong message rejected");
}

}  // namespace

int main() {
    test_sha256();
    test_sha512();
    test_hmac();
    test_hkdf();
    test_aead();
    test_x25519();
    test_ed25519();
    if (failures == 0) {
        std::printf("test_crypto: PASS\n");
        return 0;
    }
    std::printf("test_crypto: FAIL (%d)\n", failures);
    return 1;
}
