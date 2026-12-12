#pragma once

#include "bootinfo.h"

// Minimal TLS 1.3 client for M8.  Single suite
// TLS_CHACHA20_POLY1305_SHA256 (0x1303), X25519 key exchange, Ed25519
// CertificateVerify.  The server certificate is authenticated against a
// pinned Ed25519 public key (either the self-signed test certificate key or a
// CA that signed the leaf).  No system trust store, no hostname check beyond
// SNI, no certificate validity dates: there is no clock in falconOS yet.
//
// One connection at a time; this is a milestone test client, not a general
// library.  Application data uses the same tcp_session slots as M4.

namespace tls {

// Connects and performs the full handshake.  `server_name` is sent as SNI.
// `pinned_public_key` is the 32-byte Ed25519 key that must have signed the
// server certificate.  Returns false on any verification or protocol error.
bool connect(U32 ip, U16 port, const char* server_name,
             const U8 pinned_public_key[32]);

int write(const void* data, U32 length);
int read(void* data, U32 length, U32 timeout_ticks);
int pending();
bool closed();
void close();

const char* last_error();

}  // namespace tls
