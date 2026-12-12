#include "tls.h"

#include "crypto.h"
#include "lib.h"
#include "net.h"
#include "tcp_session.h"
#include "timer.h"

// TLS 1.3 client, single suite TLS_CHACHA20_POLY1305_SHA256 (0x1303).
// See tls.h for the scope and the pinning model.
//
// State is file-scope because M8 needs exactly one connection and the kernel
// has no allocator-friendly TLS stack yet.  A later milestone can turn this
// into an object once HTTP and multiple sockets exist.

namespace tls {
namespace {

constexpr U32 kMaxRecord = 16384 + 256;
constexpr U32 kMaxHandshake = 16384;
constexpr U16 kSuiteChaCha20 = 0x1303;
constexpr U16 kGroupX25519 = 0x001D;
constexpr U16 kSigEd25519 = 0x0807;

const char* g_error = "";
int g_slot = -1;

U8 g_transcript[kMaxHandshake];
U32 g_transcript_len = 0;
U8 g_hs[kMaxHandshake];
U32 g_hs_len = 0;
U8 g_record[kMaxRecord];
U8 g_txplain[kMaxRecord];
U8 g_txrecord[5 + kMaxRecord];
U8 g_app[kMaxRecord];
U32 g_app_len = 0;
U32 g_app_pos = 0;

U8 g_client_random[32];
U8 g_session_id[32];
U8 g_client_private[32];
U8 g_client_public[32];

struct Keys {
    U8 key[32];
    U8 iv[12];
    U64 seq;
};

Keys g_client_hs;
Keys g_server_hs;
Keys g_client_app;
Keys g_server_app;

U8 g_server_hs_secret[32];
U8 g_client_hs_secret[32];
U8 g_master_secret[32];

bool hs_consume_length(const U8* message, U32 length);

bool fail(const char* message) {
    g_error = message;
    return false;
}

U16 load16(const U8* p) {
    return static_cast<U16>((static_cast<U16>(p[0]) << 8) | p[1]);
}

void store16(U8* p, U16 value) {
    p[0] = static_cast<U8>(value >> 8);
    p[1] = static_cast<U8>(value);
}

void store24(U8* p, U32 value) {
    p[0] = static_cast<U8>(value >> 16);
    p[1] = static_cast<U8>(value >> 8);
    p[2] = static_cast<U8>(value);
}

U32 string_length(const char* text) {
    U32 length = 0;
    while (text[length] != '\0') ++length;
    return length;
}

void random_bytes(U8* out, U32 length) {
    // No entropy source yet.  Mix the timer and the network PRNG.  This is
    // enough to keep test handshakes distinct, not enough for production.
    const U64 ticks = timer_ticks();
    for (U32 i = 0; i < length; ++i) {
        const U32 value = net_random();
        out[i] = static_cast<U8>((value >> ((i & 3) * 8)) ^
                                 (ticks >> ((i & 7) * 8)));
    }
}

bool read_exact(U8* data, U32 length, U32 timeout_ticks) {
    U32 got = 0;
    while (got < length) {
        const int count =
            tcp_session_recv(static_cast<U32>(g_slot), data + got,
                             length - got, timeout_ticks);
        if (count <= 0) return false;
        got += static_cast<U32>(count);
    }
    return true;
}

void make_nonce(U8 nonce[12], const Keys& keys) {
    memcpy(nonce, keys.iv, 12);
    for (int i = 0; i < 8; ++i) {
        nonce[11 - i] ^= static_cast<U8>(keys.seq >> (i * 8));
    }
}

// Reads one record.  For encrypted records the inner content type is returned
// separately.  Plaintext ChangeCipherSpec records (middlebox compatibility)
// are skipped.
bool read_record(bool encrypted, Keys* keys, U8* out, U32 out_capacity,
                 U32* out_length, U8* content_type, U32 timeout_ticks) {
    for (;;) {
        U8 header[5];
        if (!read_exact(header, 5, timeout_ticks)) {
            return fail("tls: connection closed reading record");
        }
        const U32 length = static_cast<U32>((header[3] << 8) | header[4]);
        if (length > kMaxRecord) return fail("tls: record too long");
        if (!read_exact(g_record, length, timeout_ticks)) {
            return fail("tls: short record");
        }

        if (header[0] == 20) {
            if (length == 1 && g_record[0] == 1) continue;
            return fail("tls: invalid change_cipher_spec");
        }

        if (!encrypted) {
            if (header[0] == 21) return fail("tls: alert from server");
            if (header[0] != 22) return fail("tls: unexpected plaintext record");
            if (length > out_capacity) return fail("tls: plaintext too long");
            memcpy(out, g_record, length);
            *out_length = length;
            *content_type = 22;
            return true;
        }

        if (header[0] != 23) {
            return fail("tls: unexpected encrypted record type");
        }
        if (length < 17) return fail("tls: encrypted record too short");
        const U32 plaintext_length = length - 16;
        if (plaintext_length > out_capacity) {
            return fail("tls: plaintext too long");
        }
        U8 nonce[12];
        make_nonce(nonce, *keys);
        if (!crypto::chacha20_poly1305_decrypt(
                keys->key, nonce, header, 5, g_record, plaintext_length,
                g_record + plaintext_length, out)) {
            return fail("tls: record authentication failed");
        }
        ++keys->seq;

        U32 end = plaintext_length;
        while (end > 0 && out[end - 1] == 0) --end;
        if (end == 0) return fail("tls: empty inner plaintext");
        const U8 type = out[end - 1];
        if (type == 21) return fail("tls: encrypted alert");
        *content_type = type;
        *out_length = end - 1;
        return true;
    }
}

bool hs_read_message(const U8** message, U32* message_length, Keys* keys,
                     U32 timeout_ticks) {
    for (;;) {
        if (g_hs_len >= 4) {
            const U32 total =
                4 + ((static_cast<U32>(g_hs[1]) << 16) |
                     (static_cast<U32>(g_hs[2]) << 8) | g_hs[3]);
            if (total > kMaxHandshake) {
                return fail("tls: handshake message too large");
            }
            if (g_hs_len >= total) {
                *message = g_hs;
                *message_length = total;
                return true;
            }
        }
        U8 type = 0;
        U32 length = 0;
        if (!read_record(true, keys, g_hs + g_hs_len,
                         kMaxHandshake - g_hs_len, &length, &type,
                         timeout_ticks)) {
            return false;
        }
        if (type != 22) return fail("tls: expected handshake data");
        g_hs_len += length;
    }
}

bool hs_read_unencrypted(const U8** message, U32* message_length) {
    U8 type = 0;
    U32 length = 0;
    if (!read_record(false, nullptr, g_hs, sizeof(g_hs), &length, &type,
                     500)) {
        return false;
    }
    if (type != 22) return fail("tls: expected a plaintext handshake record");
    if (length < 4) return fail("tls: short plaintext handshake");
    const U32 total =
        4 + ((static_cast<U32>(g_hs[1]) << 16) |
             (static_cast<U32>(g_hs[2]) << 8) | g_hs[3]);
    if (total > length) {
        return fail("tls: fragmented plaintext handshake");
    }
    g_hs_len = length;
    *message = g_hs;
    *message_length = total;
    return true;
}

bool hs_consume(U32 length) {
    if (g_transcript_len + length > sizeof(g_transcript)) {
        return fail("tls: transcript overflow");
    }
    memcpy(g_transcript + g_transcript_len, g_hs, length);
    g_transcript_len += length;
    memmove(g_hs, g_hs + length, g_hs_len - length);
    g_hs_len -= length;
    return true;
}

void hkdf_expand_label(const U8 secret[32], const char* label,
                       const U8* context, U32 context_length, U8* out,
                       U32 out_length) {
    U8 info[512];
    U32 pos = 0;
    info[pos++] = static_cast<U8>(out_length >> 8);
    info[pos++] = static_cast<U8>(out_length);
    const U32 label_length = string_length(label);
    const U32 full_label = 6 + label_length;
    info[pos++] = static_cast<U8>(full_label);
    memcpy(info + pos, "tls13 ", 6);
    pos += 6;
    memcpy(info + pos, label, label_length);
    pos += label_length;
    info[pos++] = static_cast<U8>(context_length);
    if (context_length != 0) {
        memcpy(info + pos, context, context_length);
        pos += context_length;
    }
    crypto::hkdf_expand_sha256(secret, info, pos, out, out_length);
}

void derive_secret(const U8 secret[32], const char* label, U8 out[32]) {
    U8 transcript_hash[32];
    crypto::sha256(g_transcript, g_transcript_len, transcript_hash);
    hkdf_expand_label(secret, label, transcript_hash, 32, out, 32);
}

void traffic_keys(const U8 secret[32], Keys* keys) {
    hkdf_expand_label(secret, "key", nullptr, 0, keys->key, 32);
    hkdf_expand_label(secret, "iv", nullptr, 0, keys->iv, 12);
    keys->seq = 0;
}

bool send_plain_handshake(const U8* message, U32 length) {
    if (length + 5 > sizeof(g_txrecord)) {
        return fail("tls: handshake message too large to send");
    }
    g_txrecord[0] = 22;
    g_txrecord[1] = 3;
    g_txrecord[2] = 3;
    store16(g_txrecord + 3, static_cast<U16>(length));
    memcpy(g_txrecord + 5, message, length);
    const int sent =
        tcp_session_send(static_cast<U32>(g_slot), g_txrecord, length + 5);
    if (sent != static_cast<int>(length + 5)) {
        return fail("tls: send failed");
    }
    return true;
}

bool send_encrypted(Keys* keys, U8 content_type, const U8* data,
                    U32 length) {
    if (length + 1 > sizeof(g_txplain) || length + 1 + 5 + 16 > sizeof(g_txrecord)) {
        return fail("tls: plaintext chunk too large to send");
    }
    memcpy(g_txplain, data, length);
    g_txplain[length] = content_type;
    const U32 plaintext_length = length + 1;

    g_txrecord[0] = 23;
    g_txrecord[1] = 3;
    g_txrecord[2] = 3;
    store16(g_txrecord + 3, static_cast<U16>(plaintext_length + 16));

    U8 nonce[12];
    make_nonce(nonce, *keys);
    U8 tag[16];
    crypto::chacha20_poly1305_encrypt(keys->key, nonce, g_txrecord, 5,
                                      g_txplain, plaintext_length,
                                      g_txrecord + 5, tag);
    memcpy(g_txrecord + 5 + plaintext_length, tag, 16);
    ++keys->seq;

    const U32 total = 5 + plaintext_length + 16;
    const int sent =
        tcp_session_send(static_cast<U32>(g_slot), g_txrecord, total);
    if (sent != static_cast<int>(total)) {
        return fail("tls: send failed");
    }
    return true;
}

struct Cursor {
    const U8* data;
    U32 length;
    U32 pos;
};

bool cursor_take(Cursor* cursor, U32 count, const U8** out) {
    if (cursor->pos + count > cursor->length) return false;
    *out = cursor->data + cursor->pos;
    cursor->pos += count;
    return true;
}

bool cursor_u8(Cursor* cursor, U8* value) {
    const U8* data = nullptr;
    if (!cursor_take(cursor, 1, &data)) return false;
    *value = data[0];
    return true;
}

bool cursor_u16(Cursor* cursor, U16* value) {
    const U8* data = nullptr;
    if (!cursor_take(cursor, 2, &data)) return false;
    *value = load16(data);
    return true;
}

bool build_client_hello(const char* server_name) {
    U8 message[512];
    U32 pos = 0;
    message[pos++] = 1;  // ClientHello
    message[pos++] = 0;
    message[pos++] = 0;
    message[pos++] = 0;
    store16(message + pos, 0x0303);  // legacy_version
    pos += 2;
    memcpy(message + pos, g_client_random, 32);
    pos += 32;
    message[pos++] = 32;
    memcpy(message + pos, g_session_id, 32);
    pos += 32;
    store16(message + pos, 2);
    pos += 2;
    store16(message + pos, kSuiteChaCha20);
    pos += 2;
    message[pos++] = 1;
    message[pos++] = 0;

    const U32 extensions_start = pos;
    pos += 2;

    // server_name
    const U32 name_length = string_length(server_name);
    if (name_length > 255) return fail("tls: server name too long");
    store16(message + pos, 0);
    pos += 2;
    store16(message + pos, static_cast<U16>(5 + name_length));
    pos += 2;
    store16(message + pos, static_cast<U16>(3 + name_length));
    pos += 2;
    message[pos++] = 0;  // host_name
    store16(message + pos, static_cast<U16>(name_length));
    pos += 2;
    memcpy(message + pos, server_name, name_length);
    pos += name_length;

    // supported_groups: x25519
    store16(message + pos, 10);
    pos += 2;
    store16(message + pos, 4);
    pos += 2;
    store16(message + pos, 2);
    pos += 2;
    store16(message + pos, kGroupX25519);
    pos += 2;

    // signature_algorithms: ed25519
    store16(message + pos, 13);
    pos += 2;
    store16(message + pos, 4);
    pos += 2;
    store16(message + pos, 2);
    pos += 2;
    store16(message + pos, kSigEd25519);
    pos += 2;

    // supported_versions: TLS 1.3
    store16(message + pos, 43);
    pos += 2;
    store16(message + pos, 3);
    pos += 2;
    message[pos++] = 2;
    store16(message + pos, 0x0304);
    pos += 2;

    // key_share: x25519, one share
    store16(message + pos, 51);
    pos += 2;
    store16(message + pos, 38);
    pos += 2;
    store16(message + pos, 36);
    pos += 2;
    store16(message + pos, kGroupX25519);
    pos += 2;
    store16(message + pos, 32);
    pos += 2;
    memcpy(message + pos, g_client_public, 32);
    pos += 32;

    store16(message + extensions_start,
            static_cast<U16>(pos - extensions_start - 2));
    const U32 body_length = pos - 4;
    store24(message + 1, body_length);

    if (!hs_consume_length(message, pos)) return false;
    return send_plain_handshake(message, pos);
}

bool hs_consume_length(const U8* message, U32 length) {
    if (g_transcript_len + length > sizeof(g_transcript)) {
        return fail("tls: transcript overflow");
    }
    memcpy(g_transcript + g_transcript_len, message, length);
    g_transcript_len += length;
    return true;
}

bool parse_server_hello(const U8* message, U32 length, U8 server_key[32]) {
    if (length < 4 || message[0] != 2) {
        return fail("tls: expected ServerHello");
    }
    Cursor cursor{message + 4, length - 4, 0};
    const U8* data = nullptr;
    if (!cursor_take(&cursor, 2, &data) || data[0] != 3 || data[1] != 3) {
        return fail("tls: bad ServerHello version");
    }
    if (!cursor_take(&cursor, 32, &data)) return fail("tls: short ServerHello");
    U8 session_length = 0;
    if (!cursor_u8(&cursor, &session_length)) {
        return fail("tls: short ServerHello");
    }
    if (!cursor_take(&cursor, session_length, &data)) {
        return fail("tls: short ServerHello session id");
    }
    U16 suite = 0;
    if (!cursor_u16(&cursor, &suite) || suite != kSuiteChaCha20) {
        return fail("tls: server chose an unsupported cipher suite");
    }
    U8 compression = 0;
    if (!cursor_u8(&cursor, &compression) || compression != 0) {
        return fail("tls: bad compression method");
    }
    U16 extensions_length = 0;
    if (!cursor_u16(&cursor, &extensions_length)) {
        return fail("tls: short ServerHello extensions");
    }
    const U32 extensions_end = cursor.pos + extensions_length;
    if (extensions_end > cursor.length) {
        return fail("tls: ServerHello extensions overflow");
    }

    bool have_version = false;
    bool have_key = false;
    while (cursor.pos < extensions_end) {
        U16 type = 0;
        U16 length16 = 0;
        if (!cursor_u16(&cursor, &type) || !cursor_u16(&cursor, &length16) ||
            !cursor_take(&cursor, length16, &data)) {
            return fail("tls: malformed ServerHello extension");
        }
        if (type == 43) {  // supported_versions
            if (length16 != 2 || data[0] != 3 || data[1] != 4) {
                return fail("tls: server did not select TLS 1.3");
            }
            have_version = true;
        } else if (type == 51) {  // key_share
            if (length16 < 4) return fail("tls: short key_share");
            const U16 group = load16(data);
            const U16 key_length = load16(data + 2);
            if (group != kGroupX25519 || key_length != 32 ||
                length16 < 4 + 32) {
                return fail("tls: unsupported server key share");
            }
            memcpy(server_key, data + 4, 32);
            have_key = true;
        }
    }
    if (!have_version) return fail("tls: missing supported_versions");
    if (!have_key) return fail("tls: missing key_share");
    return true;
}

// ------------------------------ DER ------------------------------------

struct DerElement {
    U8 tag;
    const U8* raw;
    U32 total;
    const U8* content;
    U32 content_length;
};

bool der_parse(const U8* data, U32 available, U32 offset, DerElement* out) {
    if (offset + 2 > available) return false;
    U32 pos = offset;
    const U8 tag = data[pos++];
    U32 length = data[pos++];
    if ((length & 0x80) != 0) {
        const U32 count = length & 0x7F;
        if (count == 0 || count > 4 || pos + count > available) return false;
        length = 0;
        for (U32 i = 0; i < count; ++i) {
            length = (length << 8) | data[pos++];
        }
    }
    if (pos + length > available) return false;
    out->tag = tag;
    out->raw = data + offset;
    out->total = pos - offset + length;
    out->content = data + pos;
    out->content_length = length;
    return true;
}

bool extract_ed25519_key(const U8* data, U32 length, U8 out[32]) {
    // SubjectPublicKeyInfo ends with OID 1.3.101.112 (Ed25519),
    // BIT STRING (33 bytes, unused=0), then the 32-byte key.
    const U8 pattern[8] = {0x06, 0x03, 0x2B, 0x65, 0x70,
                           0x03, 0x21, 0x00};
    for (U32 i = 0; i + 8 + 32 <= length; ++i) {
        bool match = true;
        for (U32 j = 0; j < 8; ++j) {
            if (data[i + j] != pattern[j]) { match = false; break; }
        }
        if (match) {
            memcpy(out, data + i + 8, 32);
            return true;
        }
    }
    return false;
}

bool verify_certificate(const U8* certificate, U32 length,
                        const U8 pinned_key[32], U8 leaf_key[32]) {
    DerElement outer;
    if (!der_parse(certificate, length, 0, &outer) || outer.tag != 0x30 ||
        outer.total != length) {
        return fail("tls: malformed certificate");
    }
    DerElement tbs;
    if (!der_parse(outer.content, outer.content_length, 0, &tbs) ||
        tbs.tag != 0x30) {
        return fail("tls: malformed tbsCertificate");
    }
    U32 offset = tbs.total;
    DerElement algorithm;
    if (!der_parse(outer.content, outer.content_length, offset, &algorithm) ||
        algorithm.tag != 0x30) {
        return fail("tls: malformed certificate algorithm");
    }
    offset += algorithm.total;
    DerElement signature;
    if (!der_parse(outer.content, outer.content_length, offset, &signature) ||
        signature.tag != 0x03 || signature.content_length != 65 ||
        signature.content[0] != 0) {
        return fail("tls: malformed certificate signature");
    }
    if (!crypto::ed25519_verify(pinned_key, tbs.raw, tbs.total,
                                signature.content + 1)) {
        return fail("tls: certificate signature does not match pinned key");
    }
    if (!extract_ed25519_key(certificate, length, leaf_key)) {
        return fail("tls: certificate key is not Ed25519");
    }
    return true;
}

bool verify_certificate_verify(const U8* message, U32 length,
                               const U8 leaf_key[32]) {
    if (length < 8 || message[0] != 15) {
        return fail("tls: expected CertificateVerify");
    }
    Cursor cursor{message + 4, length - 4, 0};
    U16 algorithm = 0;
    U16 signature_length = 0;
    const U8* signature = nullptr;
    if (!cursor_u16(&cursor, &algorithm) ||
        !cursor_u16(&cursor, &signature_length) ||
        !cursor_take(&cursor, signature_length, &signature)) {
        return fail("tls: malformed CertificateVerify");
    }
    if (algorithm != kSigEd25519 || signature_length != 64) {
        return fail("tls: unsupported CertificateVerify algorithm");
    }

    const char kContext[] = "TLS 1.3, server CertificateVerify";
    U8 content[64 + sizeof(kContext) - 1 + 1 + 32];
    memset(content, 0x20, 64);
    memcpy(content + 64, kContext, sizeof(kContext) - 1);
    content[64 + sizeof(kContext) - 1] = 0;
    crypto::sha256(g_transcript, g_transcript_len,
                   content + 64 + sizeof(kContext));
    if (!crypto::ed25519_verify(leaf_key, content, sizeof(content),
                                signature)) {
        return fail("tls: CertificateVerify signature invalid");
    }
    return true;
}

bool verify_finished(const U8* message, U32 length, const U8 secret[32]) {
    if (length != 4 + 32 || message[0] != 20) {
        return fail("tls: expected Finished");
    }
    U8 finished_key[32];
    hkdf_expand_label(secret, "finished", nullptr, 0, finished_key, 32);
    U8 transcript_hash[32];
    crypto::sha256(g_transcript, g_transcript_len, transcript_hash);
    U8 expected[32];
    crypto::hmac_sha256(finished_key, 32, transcript_hash, 32, expected);
    if (memcmp(expected, message + 4, 32) != 0) {
        return fail("tls: server Finished verification failed");
    }
    return true;
}

bool derive_handshake_secrets(const U8 shared[32]) {
    U8 zeros[32] = {0};
    U8 empty_hash[32];
    crypto::sha256("", 0, empty_hash);

    U8 early_secret[32];
    crypto::hkdf_extract_sha256(nullptr, 0, zeros, 32, early_secret);
    U8 derived[32];
    hkdf_expand_label(early_secret, "derived", empty_hash, 32, derived, 32);

    U8 handshake_secret[32];
    crypto::hkdf_extract_sha256(derived, 32, shared, 32, handshake_secret);

    derive_secret(handshake_secret, "c hs traffic", g_client_hs_secret);
    derive_secret(handshake_secret, "s hs traffic", g_server_hs_secret);

    U8 derived2[32];
    hkdf_expand_label(handshake_secret, "derived", empty_hash, 32, derived2,
                      32);
    U8 master_secret[32];
    crypto::hkdf_extract_sha256(derived2, 32, zeros, 32, master_secret);
    // Application secrets are derived after the server Finished, so keep the
    // master secret around by recomputing it at that point.  Storing it in a
    // file-scope buffer avoids a second HKDF extract with the same inputs.
    memcpy(g_master_secret, master_secret, 32);
    return true;
}

bool derive_application_secrets() {
    U8 client_secret[32];
    U8 server_secret[32];
    derive_secret(g_master_secret, "c ap traffic", client_secret);
    derive_secret(g_master_secret, "s ap traffic", server_secret);
    traffic_keys(client_secret, &g_client_app);
    traffic_keys(server_secret, &g_server_app);
    return true;
}

bool send_client_finished() {
    U8 finished_key[32];
    hkdf_expand_label(g_client_hs_secret, "finished", nullptr, 0,
                      finished_key, 32);
    U8 transcript_hash[32];
    crypto::sha256(g_transcript, g_transcript_len, transcript_hash);
    U8 message[36];
    message[0] = 20;
    store24(message + 1, 32);
    crypto::hmac_sha256(finished_key, 32, transcript_hash, 32, message + 4);
    if (!send_encrypted(&g_client_hs, 22, message, sizeof(message))) {
        return false;
    }
    return hs_consume_length(message, sizeof(message));
}

bool parse_certificate_message(const U8* message, U32 length,
                               const U8 pinned_key[32], U8 leaf_key[32]) {
    if (length < 4 || message[0] != 11) {
        return fail("tls: expected Certificate");
    }
    Cursor cursor{message + 4, length - 4, 0};
    const U8* data = nullptr;
    U8 context_length = 0;
    if (!cursor_u8(&cursor, &context_length)) {
        return fail("tls: short Certificate");
    }
    if (!cursor_take(&cursor, context_length, &data)) {
        return fail("tls: short Certificate context");
    }
    if (!cursor_take(&cursor, 3, &data)) return fail("tls: short Certificate");
    const U32 list_length =
        (static_cast<U32>(data[0]) << 16) | (static_cast<U32>(data[1]) << 8) |
        data[2];
    if (list_length > cursor.length - cursor.pos) {
        return fail("tls: Certificate list overflow");
    }
    if (!cursor_take(&cursor, 3, &data)) return fail("tls: short Certificate");
    const U32 certificate_length =
        (static_cast<U32>(data[0]) << 16) | (static_cast<U32>(data[1]) << 8) |
        data[2];
    const U8* certificate = nullptr;
    if (!cursor_take(&cursor, certificate_length, &certificate)) {
        return fail("tls: short certificate entry");
    }
    return verify_certificate(certificate, certificate_length, pinned_key,
                              leaf_key);
}

}  // namespace

bool connect(U32 ip, U16 port, const char* server_name,
             const U8 pinned_public_key[32]) {
    g_error = "";
    g_transcript_len = 0;
    g_hs_len = 0;
    g_app_len = 0;
    g_app_pos = 0;

    g_slot = tcp_session_connect(ip, port, 500);
    if (g_slot < 0) {
        fail("tls: TCP connect failed");
        return false;
    }

    random_bytes(g_client_random, sizeof(g_client_random));
    random_bytes(g_session_id, sizeof(g_session_id));
    random_bytes(g_client_private, sizeof(g_client_private));
    U8 base[32] = {9};
    crypto::x25519(g_client_public, g_client_private, base);

    if (!build_client_hello(server_name)) goto failed;

    {
        const U8* message = nullptr;
        U32 length = 0;
        if (!hs_read_unencrypted(&message, &length)) goto failed;
        U8 server_public[32];
        if (!parse_server_hello(message, length, server_public)) goto failed;
        if (!hs_consume(length)) goto failed;

        U8 shared[32];
        crypto::x25519(shared, g_client_private, server_public);
        bool all_zero = true;
        for (U32 i = 0; i < 32; ++i) {
            if (shared[i] != 0) all_zero = false;
        }
        if (all_zero) {
            fail("tls: X25519 produced the all-zero shared secret");
            goto failed;
        }
        if (!derive_handshake_secrets(shared)) goto failed;
        traffic_keys(g_client_hs_secret, &g_client_hs);
        traffic_keys(g_server_hs_secret, &g_server_hs);

        // EncryptedExtensions
        if (!hs_read_message(&message, &length, &g_server_hs, 500)) goto failed;
        if (length < 4 || message[0] != 8) {
            fail("tls: expected EncryptedExtensions");
            goto failed;
        }
        if (!hs_consume(length)) goto failed;

        // Certificate
        U8 leaf_key[32];
        if (!hs_read_message(&message, &length, &g_server_hs, 500)) goto failed;
        if (!parse_certificate_message(message, length, pinned_public_key,
                                       leaf_key)) {
            goto failed;
        }
        if (!hs_consume(length)) goto failed;

        // CertificateVerify
        if (!hs_read_message(&message, &length, &g_server_hs, 500)) goto failed;
        if (!verify_certificate_verify(message, length, leaf_key)) goto failed;
        if (!hs_consume(length)) goto failed;

        // Finished
        if (!hs_read_message(&message, &length, &g_server_hs, 500)) goto failed;
        if (!verify_finished(message, length, g_server_hs_secret)) goto failed;
        if (!hs_consume(length)) goto failed;

        if (!derive_application_secrets()) goto failed;
        if (!send_client_finished()) goto failed;
    }

    return true;

failed:
    tcp_session_close(static_cast<U32>(g_slot));
    g_slot = -1;
    return false;
}

int write(const void* data, U32 length) {
    if (g_slot < 0 || data == nullptr) return -1;
    const auto* bytes = static_cast<const U8*>(data);
    U32 sent = 0;
    while (sent < length) {
        U32 chunk = length - sent;
        if (chunk > 16000) chunk = 16000;
        if (!send_encrypted(&g_client_app, 23, bytes + sent, chunk)) return -1;
        sent += chunk;
    }
    return static_cast<int>(sent);
}

int read(void* data, U32 length, U32 timeout_ticks) {
    if (g_slot < 0 || data == nullptr || length == 0) return -1;
    if (g_app_pos == g_app_len) {
        for (;;) {
            U8 type = 0;
            U32 received = 0;
            if (!read_record(true, &g_server_app, g_app, sizeof(g_app),
                             &received, &type, timeout_ticks)) {
                return -1;
            }
            if (type == 23) {
                g_app_pos = 0;
                g_app_len = received;
                break;
            }
            // Inner type 22 is a post-handshake message such as
            // NewSessionTicket; skip it and keep reading.
            if (type != 22) return -1;
        }
    }
    U32 take = g_app_len - g_app_pos;
    if (take > length) take = length;
    memcpy(data, g_app + g_app_pos, take);
    g_app_pos += take;
    return static_cast<int>(take);
}

int pending() { return static_cast<int>(g_app_len - g_app_pos); }

bool closed() {
    if (g_slot < 0) return true;
    return tcp_session_closed(static_cast<U32>(g_slot));
}

void close() {
    if (g_slot >= 0) {
        tcp_session_close(static_cast<U32>(g_slot));
        g_slot = -1;
    }
}

const char* last_error() {
    return g_error[0] != '\0' ? g_error : "tls: unknown error";
}

}  // namespace tls
