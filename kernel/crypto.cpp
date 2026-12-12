#include "crypto.h"
#include "lib.h"

namespace crypto {
namespace {

// ----------------------------- helpers ---------------------------------

U32 load32le(const U8* p) {
    return static_cast<U32>(p[0]) | (static_cast<U32>(p[1]) << 8) |
           (static_cast<U32>(p[2]) << 16) | (static_cast<U32>(p[3]) << 24);
}
U64 load64le(const U8* p) {
    return static_cast<U64>(load32le(p)) |
           (static_cast<U64>(load32le(p + 4)) << 32);
}
void store32le(U8* p, U32 v) {
    p[0] = static_cast<U8>(v);
    p[1] = static_cast<U8>(v >> 8);
    p[2] = static_cast<U8>(v >> 16);
    p[3] = static_cast<U8>(v >> 24);
}
void store64le(U8* p, U64 v) {
    store32le(p, static_cast<U32>(v));
    store32le(p + 4, static_cast<U32>(v >> 32));
}
U32 rotr32(U32 x, U32 n) { return (x >> n) | (x << (32 - n)); }
U64 rotr64(U64 x, U64 n) { return (x >> n) | (x << (64 - n)); }
U32 rotl32(U32 x, U32 n) { return (x << n) | (x >> (32 - n)); }

// ----------------------------- SHA-256 ---------------------------------

const U32 kK256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

void sha256_block(Sha256Ctx* ctx, const U8* block) {
    U32 w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<U32>(block[i * 4]) << 24) |
               (static_cast<U32>(block[i * 4 + 1]) << 16) |
               (static_cast<U32>(block[i * 4 + 2]) << 8) |
               static_cast<U32>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        const U32 s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^
                       (w[i - 15] >> 3);
        const U32 s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^
                       (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    U32 a = ctx->state[0], b = ctx->state[1], c = ctx->state[2];
    U32 d = ctx->state[3], e = ctx->state[4], f = ctx->state[5];
    U32 g = ctx->state[6], h = ctx->state[7];
    for (int i = 0; i < 64; ++i) {
        const U32 s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        const U32 ch = (e & f) ^ (~e & g);
        const U32 temp1 = h + s1 + ch + kK256[i] + w[i];
        const U32 s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        const U32 maj = (a & b) ^ (a & c) ^ (b & c);
        const U32 temp2 = s0 + maj;
        h = g; g = f; f = e; e = d + temp1;
        d = c; c = b; b = a; a = temp1 + temp2;
    }
    ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c;
    ctx->state[3] += d; ctx->state[4] += e; ctx->state[5] += f;
    ctx->state[6] += g; ctx->state[7] += h;
}

// ----------------------------- SHA-512 ---------------------------------

const U64 kK512[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL,
    0xe9b5dba58189dbbcULL, 0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL,
    0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL, 0xd807aa98a3030242ULL,
    0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL,
    0xc19bf174cf692694ULL, 0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL,
    0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL, 0x2de92c6f592b0275ULL,
    0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL,
    0xbf597fc7beef0ee4ULL, 0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL,
    0x06ca6351e003826fULL, 0x142929670a0e6e70ULL, 0x27b70a8546d22ffcULL,
    0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL,
    0x92722c851482353bULL, 0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL,
    0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL, 0xd192e819d6ef5218ULL,
    0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL,
    0x34b0bcb5e19b48a8ULL, 0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL,
    0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL, 0x748f82ee5defb2fcULL,
    0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL,
    0xc67178f2e372532bULL, 0xca273eceea26619cULL, 0xd186b8c721c0c207ULL,
    0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL, 0x06f067aa72176fbaULL,
    0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL,
    0x431d67c49c100d4cULL, 0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL,
    0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL,
};

void sha512_block(Sha512Ctx* ctx, const U8* block) {
    U64 w[80];
    for (int i = 0; i < 16; ++i) {
        w[i] = 0;
        for (int j = 0; j < 8; ++j) w[i] = (w[i] << 8) | block[i * 8 + j];
    }
    for (int i = 16; i < 80; ++i) {
        const U64 s0 = rotr64(w[i - 15], 1) ^ rotr64(w[i - 15], 8) ^
                       (w[i - 15] >> 7);
        const U64 s1 = rotr64(w[i - 2], 19) ^ rotr64(w[i - 2], 61) ^
                       (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    U64 a = ctx->state[0], b = ctx->state[1], c = ctx->state[2];
    U64 d = ctx->state[3], e = ctx->state[4], f = ctx->state[5];
    U64 g = ctx->state[6], h = ctx->state[7];
    for (int i = 0; i < 80; ++i) {
        const U64 s1 = rotr64(e, 14) ^ rotr64(e, 18) ^ rotr64(e, 41);
        const U64 ch = (e & f) ^ (~e & g);
        const U64 temp1 = h + s1 + ch + kK512[i] + w[i];
        const U64 s0 = rotr64(a, 28) ^ rotr64(a, 34) ^ rotr64(a, 39);
        const U64 maj = (a & b) ^ (a & c) ^ (b & c);
        const U64 temp2 = s0 + maj;
        h = g; g = f; f = e; e = d + temp1;
        d = c; c = b; b = a; a = temp1 + temp2;
    }
    ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c;
    ctx->state[3] += d; ctx->state[4] += e; ctx->state[5] += f;
    ctx->state[6] += g; ctx->state[7] += h;
}

// --------------------------- ChaCha20 ----------------------------------

void chacha20_block(const U8 key[32], U32 counter, const U8 nonce[12],
                    U8 out[64]) {
    U32 st[16];
    st[0] = 0x61707865; st[1] = 0x3320646e;
    st[2] = 0x79622d32; st[3] = 0x6b206574;
    for (int i = 0; i < 8; ++i) st[4 + i] = load32le(key + i * 4);
    st[12] = counter;
    st[13] = load32le(nonce + 0);
    st[14] = load32le(nonce + 4);
    st[15] = load32le(nonce + 8);

    U32 x[16];
    for (int i = 0; i < 16; ++i) x[i] = st[i];
#define FQR(a, b, c, d)                    \
    a += b; d ^= a; d = rotl32(d, 16);     \
    c += d; b ^= c; b = rotl32(b, 12);     \
    a += b; d ^= a; d = rotl32(d, 8);      \
    c += d; b ^= c; b = rotl32(b, 7)
    for (int i = 0; i < 10; ++i) {
        FQR(x[0], x[4], x[8], x[12]);
        FQR(x[1], x[5], x[9], x[13]);
        FQR(x[2], x[6], x[10], x[14]);
        FQR(x[3], x[7], x[11], x[15]);
        FQR(x[0], x[5], x[10], x[15]);
        FQR(x[1], x[6], x[11], x[12]);
        FQR(x[2], x[7], x[8], x[13]);
        FQR(x[3], x[4], x[9], x[14]);
    }
#undef FQR
    for (int i = 0; i < 16; ++i) store32le(out + i * 4, x[i] + st[i]);
}

void chacha20_xor(const U8 key[32], U32 counter, const U8 nonce[12],
                  const U8* in, U32 length, U8* out) {
    U8 block[64];
    for (U32 offset = 0; offset < length; offset += 64, ++counter) {
        chacha20_block(key, counter, nonce, block);
        const U32 chunk = (length - offset) < 64 ? (length - offset) : 64;
        for (U32 i = 0; i < chunk; ++i) out[offset + i] = in[offset + i] ^ block[i];
    }
}

// --------------------------- Poly1305 ----------------------------------

struct Poly1305 {
    U32 r[5];
    U32 h[5];
    U32 pad[4];
    U8 buffer[16];
    U32 buffer_len;
};

void poly1305_init(Poly1305* p, const U8 key[32]) {
    p->r[0] = load32le(key + 0) & 0x3ffffff;
    p->r[1] = (load32le(key + 3) >> 2) & 0x3ffff03;
    p->r[2] = (load32le(key + 6) >> 4) & 0x3ffc0ff;
    p->r[3] = (load32le(key + 9) >> 6) & 0x3f03fff;
    p->r[4] = (load32le(key + 12) >> 8) & 0x00fffff;
    p->pad[0] = load32le(key + 16);
    p->pad[1] = load32le(key + 20);
    p->pad[2] = load32le(key + 24);
    p->pad[3] = load32le(key + 28);
    for (int i = 0; i < 5; ++i) p->h[i] = 0;
    p->buffer_len = 0;
}

void poly1305_block(Poly1305* p, const U8 m[16], bool full) {
    U64 h0 = static_cast<U64>(p->h[0]) + (load32le(m + 0) & 0x3ffffff);
    U64 h1 = static_cast<U64>(p->h[1]) + ((load32le(m + 3) >> 2) & 0x3ffffff);
    U64 h2 = static_cast<U64>(p->h[2]) + ((load32le(m + 6) >> 4) & 0x3ffffff);
    U64 h3 = static_cast<U64>(p->h[3]) + ((load32le(m + 9) >> 6) & 0x3ffffff);
    U64 h4 = static_cast<U64>(p->h[4]) +
             ((load32le(m + 12) >> 8) | (full ? 0x01000000ULL : 0));

    const U64 r0 = p->r[0];
    const U64 r1 = p->r[1];
    const U64 r2 = p->r[2];
    const U64 r3 = p->r[3];
    const U64 r4 = p->r[4];
    const U64 s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;

    U64 d0 = h0 * r0 + h1 * s4 + h2 * s3 + h3 * s2 + h4 * s1;
    U64 d1 = h0 * r1 + h1 * r0 + h2 * s4 + h3 * s3 + h4 * s2;
    U64 d2 = h0 * r2 + h1 * r1 + h2 * r0 + h3 * s4 + h4 * s3;
    U64 d3 = h0 * r3 + h1 * r2 + h2 * r1 + h3 * r0 + h4 * s4;
    U64 d4 = h0 * r4 + h1 * r3 + h2 * r2 + h3 * r1 + h4 * r0;

    U64 c = d0 >> 26; h0 = d0 & 0x3ffffff; d1 += c;
    c = d1 >> 26; h1 = d1 & 0x3ffffff; d2 += c;
    c = d2 >> 26; h2 = d2 & 0x3ffffff; d3 += c;
    c = d3 >> 26; h3 = d3 & 0x3ffffff; d4 += c;
    c = d4 >> 26; h4 = d4 & 0x3ffffff; h0 += c * 5;
    c = h0 >> 26; h0 &= 0x3ffffff; h1 += c;

    p->h[0] = static_cast<U32>(h0);
    p->h[1] = static_cast<U32>(h1);
    p->h[2] = static_cast<U32>(h2);
    p->h[3] = static_cast<U32>(h3);
    p->h[4] = static_cast<U32>(h4);
}

void poly1305_update(Poly1305* p, const U8* data, U32 length) {
    while (length != 0) {
        if (p->buffer_len == 0 && length >= 16) {
            poly1305_block(p, data, true);
            data += 16;
            length -= 16;
            continue;
        }
        U32 take = 16 - p->buffer_len;
        if (take > length) take = length;
        memcpy(p->buffer + p->buffer_len, data, take);
        p->buffer_len += take;
        data += take;
        length -= take;
        if (p->buffer_len == 16) {
            poly1305_block(p, p->buffer, true);
            p->buffer_len = 0;
        }
    }
}

void poly1305_finish(Poly1305* p, U8 mac[16]) {
    if (p->buffer_len != 0) {
        p->buffer[p->buffer_len] = 1;
        for (U32 i = p->buffer_len + 1; i < 16; ++i) p->buffer[i] = 0;
        poly1305_block(p, p->buffer, false);
    }

    U64 h0 = p->h[0], h1 = p->h[1], h2 = p->h[2], h3 = p->h[3], h4 = p->h[4];
    U64 c = h1 >> 26; h1 &= 0x3ffffff; h2 += c;
    c = h2 >> 26; h2 &= 0x3ffffff; h3 += c;
    c = h3 >> 26; h3 &= 0x3ffffff; h4 += c;
    c = h4 >> 26; h4 &= 0x3ffffff; h0 += c * 5;
    c = h0 >> 26; h0 &= 0x3ffffff; h1 += c;

    U64 g0 = h0 + 5; c = g0 >> 26; g0 &= 0x3ffffff;
    U64 g1 = h1 + c; c = g1 >> 26; g1 &= 0x3ffffff;
    U64 g2 = h2 + c; c = g2 >> 26; g2 &= 0x3ffffff;
    U64 g3 = h3 + c; c = g3 >> 26; g3 &= 0x3ffffff;
    U64 g4 = h4 + c - (1ULL << 26);

    U64 mask = (g4 >> 63) - 1;  // 0 when h >= p, ~0 otherwise
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
    mask = ~mask;
    h0 = (h0 & mask) | g0;
    h1 = (h1 & mask) | g1;
    h2 = (h2 & mask) | g2;
    h3 = (h3 & mask) | g3;
    h4 = (h4 & mask) | g4;

    U64 f0 = (h0 | (h1 << 26)) & 0xffffffffULL;
    U64 f1 = ((h1 >> 6) | (h2 << 20)) & 0xffffffffULL;
    U64 f2 = ((h2 >> 12) | (h3 << 14)) & 0xffffffffULL;
    U64 f3 = ((h3 >> 18) | (h4 << 8)) & 0xffffffffULL;

    f0 += p->pad[0]; c = f0 >> 32; f0 &= 0xffffffffULL;
    f1 += p->pad[1] + c; c = f1 >> 32; f1 &= 0xffffffffULL;
    f2 += p->pad[2] + c; c = f2 >> 32; f2 &= 0xffffffffULL;
    f3 += p->pad[3] + c; f3 &= 0xffffffffULL;

    store32le(mac + 0, static_cast<U32>(f0));
    store32le(mac + 4, static_cast<U32>(f1));
    store32le(mac + 8, static_cast<U32>(f2));
    store32le(mac + 12, static_cast<U32>(f3));
}

void poly1305_mac(const U8 key[32], const U8* aad, U32 aad_len,
                  const U8* ct, U32 ct_len, U8 tag[16]) {
    Poly1305 p;
    poly1305_init(&p, key);
    if (aad_len != 0) {
        poly1305_update(&p, aad, aad_len);
        const U32 rem = aad_len & 15;
        if (rem != 0) {
            U8 zero[16] = {0};
            poly1305_update(&p, zero, 16 - rem);
        }
    }
    if (ct_len != 0) {
        poly1305_update(&p, ct, ct_len);
        const U32 rem = ct_len & 15;
        if (rem != 0) {
            U8 zero[16] = {0};
            poly1305_update(&p, zero, 16 - rem);
        }
    }
    U8 lengths[16];
    store64le(lengths, aad_len);
    store64le(lengths + 8, ct_len);
    poly1305_update(&p, lengths, 16);
    poly1305_finish(&p, tag);
}

// ------------------------- field arithmetic ----------------------------

struct Fe {
    U64 v[5];
};

constexpr U64 kMask51 = (1ULL << 51) - 1;

void fe_carry(Fe* h) {
    for (int i = 0; i < 4; ++i) {
        h->v[i + 1] += h->v[i] >> 51;
        h->v[i] &= kMask51;
    }
    h->v[0] += 19 * (h->v[4] >> 51);
    h->v[4] &= kMask51;
    h->v[1] += h->v[0] >> 51;
    h->v[0] &= kMask51;
}

void fe_mul(Fe* out, const Fe* a, const Fe* b) {
    unsigned __int128 t[5] = {0, 0, 0, 0, 0};
    for (int i = 0; i < 5; ++i) {
        for (int j = 0; j < 5; ++j) {
            const unsigned __int128 prod =
                static_cast<unsigned __int128>(a->v[i]) * b->v[j];
            const int k = i + j;
            if (k < 5) {
                t[k] += prod;
            } else {
                t[k - 5] += 19 * prod;
            }
        }
    }
    U64 r[5];
    unsigned __int128 carry = 0;
    for (int i = 0; i < 5; ++i) {
        carry += t[i];
        r[i] = static_cast<U64>(carry) & kMask51;
        carry >>= 51;
    }
    r[0] += 19 * static_cast<U64>(carry);
    for (int i = 0; i < 5; ++i) out->v[i] = r[i];
    fe_carry(out);
    fe_carry(out);
}

void fe_sq(Fe* out, const Fe* a) { fe_mul(out, a, a); }

void fe_add(Fe* out, const Fe* a, const Fe* b) {
    for (int i = 0; i < 5; ++i) out->v[i] = a->v[i] + b->v[i];
    fe_carry(out);
}

void fe_sub(Fe* out, const Fe* a, const Fe* b) {
    const unsigned __int128 two52 = static_cast<unsigned __int128>(1) << 52;
    unsigned __int128 t[5];
    t[0] = static_cast<unsigned __int128>(a->v[0]) + (two52 - 38) - b->v[0];
    for (int i = 1; i < 5; ++i) {
        t[i] = static_cast<unsigned __int128>(a->v[i]) + (two52 - 2) - b->v[i];
    }
    U64 r[5];
    unsigned __int128 carry = 0;
    for (int i = 0; i < 5; ++i) {
        carry += t[i];
        r[i] = static_cast<U64>(carry) & kMask51;
        carry >>= 51;
    }
    r[0] += 19 * static_cast<U64>(carry);
    for (int i = 0; i < 5; ++i) out->v[i] = r[i];
    fe_carry(out);
    fe_carry(out);
}

void fe_frombytes(Fe* out, const U8 s[32]) {
    U64 h0 = load64le(s + 0);
    U64 h1 = load64le(s + 6);
    U64 h2 = load64le(s + 12);
    U64 h3 = load64le(s + 19);
    U64 h4 = load64le(s + 24);
    out->v[0] = h0 & kMask51;
    out->v[1] = (h1 >> 3) & kMask51;
    out->v[2] = (h2 >> 6) & kMask51;
    out->v[3] = (h3 >> 1) & kMask51;
    out->v[4] = (h4 >> 12) & kMask51;
}

void fe_tobytes(U8 out[32], const Fe* h) {
    Fe t = *h;
    fe_carry(&t);
    fe_carry(&t);

    const unsigned __int128 t0 =
        static_cast<unsigned __int128>(t.v[0]) |
        (static_cast<unsigned __int128>(t.v[1]) << 51);
    const unsigned __int128 t1 = (t.v[1] >> 13) |
                                 (static_cast<unsigned __int128>(t.v[2]) << 38);
    const unsigned __int128 t2 = (t.v[2] >> 26) |
                                 (static_cast<unsigned __int128>(t.v[3]) << 25);
    const unsigned __int128 t3 = (t.v[3] >> 39) |
                                 (static_cast<unsigned __int128>(t.v[4]) << 12);
    U8 s[32];
    U64 words[4] = {static_cast<U64>(t0), static_cast<U64>(t1),
                    static_cast<U64>(t2), static_cast<U64>(t3)};
    for (int i = 0; i < 4; ++i) store64le(s + i * 8, words[i]);

    // p = 2^255 - 19, little-endian.
    U8 p[32];
    p[0] = 0xED;
    for (int i = 1; i < 31; ++i) p[i] = 0xFF;
    p[31] = 0x7F;
    for (int iter = 0; iter < 2; ++iter) {
        bool ge = false;
        for (int i = 31; i >= 0; --i) {
            if (s[i] != p[i]) { ge = s[i] > p[i]; break; }
        }
        if (!ge) break;
        int borrow = 0;
        for (int i = 0; i < 32; ++i) {
            int d = static_cast<int>(s[i]) - p[i] - borrow;
            if (d < 0) { d += 256; borrow = 1; } else { borrow = 0; }
            s[i] = static_cast<U8>(d);
        }
    }
    memcpy(out, s, 32);
}

void fe_pow(Fe* out, const Fe* base, const U8 exponent[32]) {
    Fe result;
    result.v[0] = 1; result.v[1] = 0; result.v[2] = 0;
    result.v[3] = 0; result.v[4] = 0;
    for (int bit = 255; bit >= 0; --bit) {
        fe_sq(&result, &result);
        if ((exponent[bit >> 3] >> (bit & 7)) & 1) {
            fe_mul(&result, &result, base);
        }
    }
    *out = result;
}

// p - 2 = 2^255 - 21
const U8 kExpPminus2[32] = {
    0xEB, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x7F,
};
// (p - 5) / 8 = 2^252 - 3
const U8 kExpSqrt[32] = {
    0xFD, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x0F,
};

void fe_invert(Fe* out, const Fe* a) { fe_pow(out, a, kExpPminus2); }

bool fe_equal(const Fe* a, const Fe* b) {
    U8 x[32], y[32];
    fe_tobytes(x, a);
    fe_tobytes(y, b);
    return memcmp(x, y, 32) == 0;
}

// sqrt(-1) mod p, little-endian.
const U8 kSqrtM1Bytes[32] = {
    0xB0, 0xA0, 0x0E, 0x4A, 0x27, 0x1B, 0xEE, 0xC4,
    0x78, 0xE4, 0x2F, 0xAD, 0x06, 0x18, 0x43, 0x2F,
    0xA7, 0xD7, 0xFB, 0x3D, 0x99, 0x00, 0x4D, 0x2B,
    0x0B, 0xDF, 0xC1, 0x4F, 0x80, 0x24, 0x83, 0x2B,
};

// d = -121665 / 121666, little-endian.
const U8 kDBytes[32] = {
    0xA3, 0x78, 0x59, 0x13, 0xCA, 0x4D, 0xEB, 0x75,
    0xAB, 0xD8, 0x41, 0x41, 0x4D, 0x0A, 0x70, 0x00,
    0x98, 0xE8, 0x79, 0x77, 0x79, 0x40, 0xC7, 0x8C,
    0x73, 0xFE, 0x6F, 0x2B, 0xEE, 0x6C, 0x03, 0x52,
};

// --------------------------- Ed25519 points ----------------------------

struct Ge {
    Fe X, Y, Z, T;
};

void ge_identity(Ge* p) {
    memset(p, 0, sizeof(*p));
    p->Y.v[0] = 1;
    p->Z.v[0] = 1;
}

// x = u * v^3 * (u * v^7)^((p-5)/8)
bool ge_x_from_y(Fe* x, const Fe* y, bool sign) {
    Fe one;
    memset(&one, 0, sizeof(one));
    one.v[0] = 1;

    Fe u, v, v3, v7, t, sqrtm1, y2;
    fe_sq(&y2, y);
    fe_sub(&u, &y2, &one);  // u = y^2 - 1

    fe_frombytes(&t, kDBytes);
    fe_mul(&v, &y2, &t);   // v = d*y^2
    fe_add(&v, &v, &one);  // v = d*y^2 + 1

    fe_sq(&v3, &v);
    fe_mul(&v3, &v3, &v);  // v^3
    fe_sq(&v7, &v3);
    fe_mul(&v7, &v7, &v);  // v^7
    fe_mul(&t, &u, &v7);
    fe_pow(&t, &t, kExpSqrt);
    fe_mul(&t, &t, &v3);
    fe_mul(&t, &t, &u);    // x = u v^3 (u v^7)^((p-5)/8)

    Fe vx2;
    fe_sq(&vx2, &t);
    fe_mul(&vx2, &vx2, &v);
    if (!fe_equal(&vx2, &u)) {
        fe_frombytes(&sqrtm1, kSqrtM1Bytes);
        fe_mul(&t, &t, &sqrtm1);
        fe_sq(&vx2, &t);
        fe_mul(&vx2, &vx2, &v);
        if (!fe_equal(&vx2, &u)) return false;
    }

    U8 encoded[32];
    fe_tobytes(encoded, &t);
    if ((encoded[0] & 1) != (sign ? 1 : 0)) {
        Fe zero;
        memset(&zero, 0, sizeof(zero));
        fe_sub(&t, &zero, &t);
    }
    *x = t;
    return true;
}

bool ge_frombytes(Ge* p, const U8 s[32]) {
    const bool sign = (s[31] & 0x80) != 0;
    U8 ybytes[32];
    memcpy(ybytes, s, 32);
    ybytes[31] &= 0x7F;

    fe_frombytes(&p->Y, ybytes);
    if (!ge_x_from_y(&p->X, &p->Y, sign)) return false;
    p->Z.v[0] = 1; p->Z.v[1] = 0; p->Z.v[2] = 0;
    p->Z.v[3] = 0; p->Z.v[4] = 0;
    fe_mul(&p->T, &p->X, &p->Y);
    return true;
}

void ge_add(Ge* r, const Ge* p, const Ge* q) {
    Fe a, b, c, d, e, f, g, h, tmp, d2;
    fe_frombytes(&d2, kDBytes);
    fe_add(&d2, &d2, &d2);

    fe_sub(&tmp, &p->Y, &p->X);
    Fe qyx;
    fe_sub(&qyx, &q->Y, &q->X);
    fe_mul(&a, &tmp, &qyx);

    fe_add(&tmp, &p->Y, &p->X);
    Fe qys;
    fe_add(&qys, &q->Y, &q->X);
    fe_mul(&b, &tmp, &qys);

    fe_mul(&c, &p->T, &d2);
    fe_mul(&c, &c, &q->T);

    fe_mul(&d, &p->Z, &q->Z);
    fe_add(&d, &d, &d);

    fe_sub(&e, &b, &a);
    fe_sub(&f, &d, &c);
    fe_add(&g, &d, &c);
    fe_add(&h, &b, &a);

    fe_mul(&r->X, &e, &f);
    fe_mul(&r->Y, &g, &h);
    fe_mul(&r->T, &e, &h);
    fe_mul(&r->Z, &f, &g);
}

void ge_double(Ge* r, const Ge* p) {
    Fe a, b, c, d, e, f, g, h, tmp, sum;
    fe_sq(&a, &p->X);
    fe_sq(&b, &p->Y);
    fe_sq(&c, &p->Z);
    fe_add(&c, &c, &c);
    memset(&d, 0, sizeof(d));
    fe_sub(&d, &d, &a);  // a = -1

    fe_add(&tmp, &p->X, &p->Y);
    fe_sq(&sum, &tmp);
    fe_sub(&e, &sum, &a);
    fe_sub(&e, &e, &b);

    fe_add(&g, &d, &b);
    fe_sub(&f, &g, &c);
    fe_sub(&h, &d, &b);

    fe_mul(&r->X, &e, &f);
    fe_mul(&r->Y, &g, &h);
    fe_mul(&r->T, &e, &h);
    fe_mul(&r->Z, &f, &g);
}

void ge_scalarmult(Ge* r, const Ge* p, const U64 scalar[4]) {
    Ge acc;
    ge_identity(&acc);
    for (int bit = 255; bit >= 0; --bit) {
        ge_double(&acc, &acc);
        if ((scalar[bit >> 6] >> (bit & 63)) & 1) {
            ge_add(&acc, &acc, p);
        }
    }
    *r = acc;
}

bool ge_equal(const Ge* a, const Ge* b) {
    Fe ax, bx, ay, by;
    fe_mul(&ax, &a->X, &b->Z);
    fe_mul(&bx, &b->X, &a->Z);
    fe_mul(&ay, &a->Y, &b->Z);
    fe_mul(&by, &b->Y, &a->Z);
    return fe_equal(&ax, &bx) && fe_equal(&ay, &by);
}

// Base point encoding (y = 4/5, sign bit 0).
const U8 kBasePoint[32] = {
    0x58, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
    0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
    0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
    0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
};

// L = 2^252 + 27742317777372353535851937790883648493
const U64 kL[4] = {0x5812631a5cf5d3edULL, 0x14def9dea2f79cd6ULL, 0,
                   0x1000000000000000ULL};

void scalar_reduce_mod_l(U64 out[4], const U8 hash[64]) {
    U64 r[4] = {0, 0, 0, 0};
    // Ed25519 interprets the SHA-512 output as a little-endian integer.
    for (int byte = 63; byte >= 0; --byte) {
        for (int bit = 7; bit >= 0; --bit) {
            U64 carry = (hash[byte] >> bit) & 1;
            for (int i = 0; i < 4; ++i) {
                const U64 next = r[i] >> 63;
                r[i] = (r[i] << 1) | carry;
                carry = next;
            }
            bool ge = true;
            for (int i = 3; i >= 0; --i) {
                if (r[i] != kL[i]) { ge = r[i] > kL[i]; break; }
            }
            if (ge) {
                unsigned __int128 borrow = 0;
                for (int i = 0; i < 4; ++i) {
                    const unsigned __int128 t =
                        static_cast<unsigned __int128>(r[i]) - kL[i] - borrow;
                    r[i] = static_cast<U64>(t);
                    borrow = (t >> 64) & 1;
                }
            }
        }
    }
    for (int i = 0; i < 4; ++i) out[i] = r[i];
}

bool scalar_is_canonical(const U64 s[4]) {
    for (int i = 3; i >= 0; --i) {
        if (s[i] != kL[i]) return s[i] < kL[i];
    }
    return false;  // s == L is not canonical
}

}  // namespace

// ------------------------------ public ---------------------------------

void sha256_init(Sha256Ctx* ctx) {
    ctx->state[0] = 0x6a09e667; ctx->state[1] = 0xbb67ae85;
    ctx->state[2] = 0x3c6ef372; ctx->state[3] = 0xa54ff53a;
    ctx->state[4] = 0x510e527f; ctx->state[5] = 0x9b05688c;
    ctx->state[6] = 0x1f83d9ab; ctx->state[7] = 0x5be0cd19;
    ctx->bit_length = 0;
    ctx->buffer_len = 0;
}

void sha256_update(Sha256Ctx* ctx, const void* data, U32 length) {
    const auto* bytes = static_cast<const U8*>(data);
    ctx->bit_length += static_cast<U64>(length) * 8;
    while (length != 0) {
        const U32 take = (64 - ctx->buffer_len) < length
                             ? (64 - ctx->buffer_len)
                             : length;
        memcpy(ctx->buffer + ctx->buffer_len, bytes, take);
        ctx->buffer_len += take;
        bytes += take;
        length -= take;
        if (ctx->buffer_len == 64) {
            sha256_block(ctx, ctx->buffer);
            ctx->buffer_len = 0;
        }
    }
}

void sha256_final(Sha256Ctx* ctx, U8 out[32]) {
    const U64 bits = ctx->bit_length;
    const U8 pad = 0x80;
    sha256_update(ctx, &pad, 1);
    const U8 zero = 0;
    while (ctx->buffer_len != 56) sha256_update(ctx, &zero, 1);
    U8 length[8];
    for (int i = 0; i < 8; ++i) length[7 - i] = static_cast<U8>(bits >> (i * 8));
    sha256_update(ctx, length, 8);
    for (int i = 0; i < 8; ++i) {
        out[i * 4] = static_cast<U8>(ctx->state[i] >> 24);
        out[i * 4 + 1] = static_cast<U8>(ctx->state[i] >> 16);
        out[i * 4 + 2] = static_cast<U8>(ctx->state[i] >> 8);
        out[i * 4 + 3] = static_cast<U8>(ctx->state[i]);
    }
}

void sha256(const void* data, U32 length, U8 out[32]) {
    Sha256Ctx ctx;
    sha256_init(&ctx);
    sha256_update(&ctx, data, length);
    sha256_final(&ctx, out);
}

void sha512_init(Sha512Ctx* ctx) {
    ctx->state[0] = 0x6a09e667f3bcc908ULL;
    ctx->state[1] = 0xbb67ae8584caa73bULL;
    ctx->state[2] = 0x3c6ef372fe94f82bULL;
    ctx->state[3] = 0xa54ff53a5f1d36f1ULL;
    ctx->state[4] = 0x510e527fade682d1ULL;
    ctx->state[5] = 0x9b05688c2b3e6c1fULL;
    ctx->state[6] = 0x1f83d9abfb41bd6bULL;
    ctx->state[7] = 0x5be0cd19137e2179ULL;
    ctx->bit_length = 0;
    ctx->buffer_len = 0;
}

void sha512_update(Sha512Ctx* ctx, const void* data, U32 length) {
    const auto* bytes = static_cast<const U8*>(data);
    ctx->bit_length += static_cast<U64>(length) * 8;
    while (length != 0) {
        const U32 take = (128 - ctx->buffer_len) < length
                             ? (128 - ctx->buffer_len)
                             : length;
        memcpy(ctx->buffer + ctx->buffer_len, bytes, take);
        ctx->buffer_len += take;
        bytes += take;
        length -= take;
        if (ctx->buffer_len == 128) {
            sha512_block(ctx, ctx->buffer);
            ctx->buffer_len = 0;
        }
    }
}

void sha512_final(Sha512Ctx* ctx, U8 out[64]) {
    const U64 bits = ctx->bit_length;
    const U8 pad = 0x80;
    sha512_update(ctx, &pad, 1);
    const U8 zero = 0;
    while (ctx->buffer_len != 112) sha512_update(ctx, &zero, 1);
    U8 length[16] = {0};
    for (int i = 0; i < 8; ++i) length[15 - i] = static_cast<U8>(bits >> (i * 8));
    sha512_update(ctx, length, 16);
    for (int i = 0; i < 8; ++i) {
        for (int j = 0; j < 8; ++j) {
            out[i * 8 + j] = static_cast<U8>(ctx->state[i] >> (56 - j * 8));
        }
    }
}

void sha512(const void* data, U32 length, U8 out[64]) {
    Sha512Ctx ctx;
    sha512_init(&ctx);
    sha512_update(&ctx, data, length);
    sha512_final(&ctx, out);
}

void hmac_sha256(const U8* key, U32 key_length, const void* data,
                 U32 data_length, U8 out[32]) {
    U8 block[64];
    memset(block, 0, sizeof(block));
    if (key_length > 64) {
        sha256(key, key_length, block);
    } else {
        memcpy(block, key, key_length);
    }

    U8 inner[64];
    for (int i = 0; i < 64; ++i) inner[i] = block[i] ^ 0x36;
    Sha256Ctx ctx;
    sha256_init(&ctx);
    sha256_update(&ctx, inner, 64);
    sha256_update(&ctx, data, data_length);
    U8 inner_hash[32];
    sha256_final(&ctx, inner_hash);

    U8 outer[64];
    for (int i = 0; i < 64; ++i) outer[i] = block[i] ^ 0x5c;
    sha256_init(&ctx);
    sha256_update(&ctx, outer, 64);
    sha256_update(&ctx, inner_hash, 32);
    sha256_final(&ctx, out);
}

void hkdf_extract_sha256(const U8* salt, U32 salt_length, const U8* ikm,
                         U32 ikm_length, U8 prk[32]) {
    U8 zero_salt[32] = {0};
    if (salt == nullptr || salt_length == 0) {
        salt = zero_salt;
        salt_length = 32;
    }
    // Extract = HMAC(salt, ikm); HMAC's key may be any length.
    hmac_sha256(salt, salt_length, ikm, ikm_length, prk);
}

void hkdf_expand_sha256(const U8 prk[32], const U8* info, U32 info_length,
                        U8* out, U32 out_length) {
    U8 previous[32];
    U32 previous_len = 0;
    U32 generated = 0;
    U8 counter = 1;
    while (generated < out_length) {
        U8 buffer[1024];
        U32 used = 0;
        if (previous_len != 0) {
            memcpy(buffer, previous, previous_len);
            used += previous_len;
        }
        if (info != nullptr && info_length != 0) {
            memcpy(buffer + used, info, info_length);
            used += info_length;
        }
        buffer[used++] = counter;
        hmac_sha256(prk, 32, buffer, used, previous);
        previous_len = 32;
        const U32 take = (out_length - generated) < 32
                             ? (out_length - generated)
                             : 32;
        memcpy(out + generated, previous, take);
        generated += take;
        ++counter;
    }
}

bool chacha20_poly1305_encrypt(const U8 key[32], const U8 nonce[12],
                               const U8* aad, U32 aad_length,
                               const U8* plaintext, U32 plaintext_length,
                               U8* ciphertext, U8 tag[16]) {
    U8 block[64];
    chacha20_block(key, 0, nonce, block);
    chacha20_xor(key, 1, nonce, plaintext, plaintext_length, ciphertext);
    poly1305_mac(block, aad, aad_length, ciphertext, plaintext_length, tag);
    return true;
}

bool chacha20_poly1305_decrypt(const U8 key[32], const U8 nonce[12],
                               const U8* aad, U32 aad_length,
                               const U8* ciphertext, U32 ciphertext_length,
                               const U8 tag[16], U8* plaintext) {
    U8 block[64];
    chacha20_block(key, 0, nonce, block);
    U8 expected[16];
    poly1305_mac(block, aad, aad_length, ciphertext, ciphertext_length,
                 expected);
    U8 diff = 0;
    for (int i = 0; i < 16; ++i) diff |= static_cast<U8>(expected[i] ^ tag[i]);
    if (diff != 0) return false;
    chacha20_xor(key, 1, nonce, ciphertext, ciphertext_length, plaintext);
    return true;
}

void x25519(U8 out[32], const U8 scalar[32], const U8 point[32]) {
    U8 k[32];
    memcpy(k, scalar, 32);
    k[0] &= 248;
    k[31] &= 127;
    k[31] |= 64;

    Fe x1, x2, z2, x3, z3;
    fe_frombytes(&x1, point);
    memset(&x2, 0, sizeof(x2)); x2.v[0] = 1;
    memset(&z2, 0, sizeof(z2));
    x3 = x1;
    memset(&z3, 0, sizeof(z3)); z3.v[0] = 1;

    U64 swap = 0;
    for (int t = 254; t >= 0; --t) {
        const U64 bit = (k[t >> 3] >> (t & 7)) & 1;
        swap ^= bit;
        const U64 mask = 0 - swap;
        for (int i = 0; i < 5; ++i) {
            U64 x = (x2.v[i] ^ x3.v[i]) & mask;
            x2.v[i] ^= x; x3.v[i] ^= x;
            U64 z = (z2.v[i] ^ z3.v[i]) & mask;
            z2.v[i] ^= z; z3.v[i] ^= z;
        }
        swap = bit;

        Fe a, aa, b, bb, e, c, d, da, cb, t0, t1;
        fe_add(&a, &x2, &z2);
        fe_sq(&aa, &a);
        fe_sub(&b, &x2, &z2);
        fe_sq(&bb, &b);
        fe_sub(&e, &aa, &bb);
        fe_add(&c, &x3, &z3);
        fe_sub(&d, &x3, &z3);
        fe_mul(&da, &d, &a);
        fe_mul(&cb, &c, &b);

        fe_add(&t0, &da, &cb);
        fe_sq(&x3, &t0);
        fe_sub(&t1, &da, &cb);
        fe_sq(&t1, &t1);
        fe_mul(&z3, &x1, &t1);

        fe_mul(&x2, &aa, &bb);
        Fe a24e;
        memset(&a24e, 0, sizeof(a24e));
        a24e.v[0] = 121665;
        fe_mul(&a24e, &a24e, &e);
        fe_add(&a24e, &aa, &a24e);
        fe_mul(&z2, &e, &a24e);
    }

    const U64 mask = 0 - swap;
    for (int i = 0; i < 5; ++i) {
        U64 x = (x2.v[i] ^ x3.v[i]) & mask;
        x2.v[i] ^= x; x3.v[i] ^= x;
        U64 z = (z2.v[i] ^ z3.v[i]) & mask;
        z2.v[i] ^= z; z3.v[i] ^= z;
    }

    Fe inverse;
    fe_invert(&inverse, &z2);
    Fe result;
    fe_mul(&result, &x2, &inverse);
    fe_tobytes(out, &result);
}

bool ed25519_verify(const U8 public_key[32], const void* message,
                    U32 message_length, const U8 signature[64]) {
    Ge a, r;
    if (!ge_frombytes(&a, public_key)) return false;
    if (!ge_frombytes(&r, signature)) return false;

    U64 s[4];
    for (int i = 0; i < 4; ++i) s[i] = load64le(signature + 32 + i * 8);
    if (!scalar_is_canonical(s)) return false;

    Sha512Ctx ctx;
    sha512_init(&ctx);
    sha512_update(&ctx, signature, 32);
    sha512_update(&ctx, public_key, 32);
    sha512_update(&ctx, message, message_length);
    U8 hash[64];
    sha512_final(&ctx, hash);

    U64 k[4];
    scalar_reduce_mod_l(k, hash);

    Ge base;
    if (!ge_frombytes(&base, kBasePoint)) return false;

    Ge sb, ka, rka;
    ge_scalarmult(&sb, &base, s);
    ge_scalarmult(&ka, &a, k);
    ge_add(&rka, &r, &ka);
    return ge_equal(&sb, &rka);
}

}  // namespace crypto
