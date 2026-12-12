// Host-side TLS harness: compiles kernel/tls.cpp against a tiny BSD-socket
// shim so the handshake can be debugged without booting QEMU.  This file is
// never part of the kernel image.

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <winsock2.h>
#include <ws2tcpip.h>

#include "crypto.h"
#include "tcp_session.h"
#include "timer.h"
#include "tls.h"

static SOCKET g_socket = INVALID_SOCKET;
static U32 g_random_state = 0x12345678;

static bool socket_send_all(const char* data, int length) {
    int sent = 0;
    while (sent < length) {
        const int count = ::send(g_socket, data + sent, length - sent, 0);
        if (count <= 0) return false;
        sent += count;
    }
    return true;
}

int tcp_session_connect(U32 ip, U16 port, U32) {
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    g_socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (g_socket == INVALID_SOCKET) return -1;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(ip);
    if (::connect(g_socket, reinterpret_cast<sockaddr*>(&address),
                  sizeof(address)) != 0) {
        ::closesocket(g_socket);
        g_socket = INVALID_SOCKET;
        return -1;
    }
    DWORD timeout = 15000;
    setsockopt(g_socket, SOL_SOCKET, SO_RCVTIMEO,
               reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    return 0;
}

int tcp_session_send(U32, const void* data, U32 length) {
    if (g_socket == INVALID_SOCKET) return -1;
    return socket_send_all(static_cast<const char*>(data),
                           static_cast<int>(length))
               ? static_cast<int>(length)
               : -1;
}

int tcp_session_recv(U32, void* data, U32 length, U32) {
    if (g_socket == INVALID_SOCKET) return -1;
    const int count = ::recv(g_socket, static_cast<char*>(data),
                             static_cast<int>(length), 0);
    return count;
}

void tcp_session_close(U32) {
    if (g_socket != INVALID_SOCKET) {
        ::closesocket(g_socket);
        g_socket = INVALID_SOCKET;
    }
}

bool tcp_session_readable(U32) { return false; }
U32 tcp_session_pending(U32) { return 0; }
bool tcp_session_closed(U32) { return g_socket == INVALID_SOCKET; }
bool tcp_session_active(U32) { return g_socket != INVALID_SOCKET; }

U32 net_random() {
    g_random_state = g_random_state * 1664525u + 1013904223u;
    return g_random_state;
}

U64 timer_ticks() { return 1; }

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool parse_hex(const char* text, unsigned char* out, unsigned length) {
    if (std::strlen(text) != length * 2) return false;
    for (unsigned i = 0; i < length; ++i) {
        const int high = hex_nibble(text[i * 2]);
        const int low = hex_nibble(text[i * 2 + 1]);
        if (high < 0 || low < 0) return false;
        out[i] = static_cast<unsigned char>((high << 4) | low);
    }
    return true;
}

int main(int argc, char** argv) {
    const char* key_hex =
        "8734cc1e64676531c31db65d5cd98856cfc69f85f9b6620f326be76257d27622";
    if (argc > 1) key_hex = argv[1];
    int port = 8443;
    if (argc > 2) port = std::atoi(argv[2]);
    unsigned char pinned[32];
    if (!parse_hex(key_hex, pinned, sizeof(pinned))) {
        std::printf("bad pinned key\n");
        return 2;
    }

    if (!tls::connect(0x7F000001, static_cast<U16>(port), "falcon.test",
                      pinned)) {
        std::printf("tls connect failed: %s\n", tls::last_error());
        return 1;
    }
    std::printf("tls connected\n");
    const char request[] = "GET /m8.pkg\n";
    if (tls::write(request, sizeof(request) - 1) !=
        static_cast<int>(sizeof(request) - 1)) {
        std::printf("write failed: %s\n", tls::last_error());
        return 1;
    }
    unsigned char package[4096];
    unsigned total = 0;
    while (total < sizeof(package)) {
        const int count =
            tls::read(package + total, sizeof(package) - total, 5000);
        if (count <= 0) break;
        total += static_cast<unsigned>(count);
    }
    std::printf("received %u bytes\n", total);
    if (total < 12 + 64 + 1) {
        std::printf("package too short: %s\n", tls::last_error());
        return 1;
    }
    const unsigned name_length =
        static_cast<unsigned>(package[6]) | (package[7] << 8);
    const unsigned payload_length = static_cast<unsigned>(package[8]) |
                                    (package[9] << 8) |
                                    (package[10] << 16) |
                                    (package[11] << 24);
    const unsigned expected = 12 + 64 + name_length + payload_length;
    std::printf("name_len=%u payload_len=%u total=%u\n", name_length,
                payload_length, total);
    if (total < expected) {
        std::printf("short package (%u < %u)\n", total, expected);
        return 1;
    }
    unsigned char message[4096];
    std::memcpy(message, package, 12);
    std::memcpy(message + 12, package + 12 + 64, name_length + payload_length);
    if (!crypto::ed25519_verify(pinned, message,
                                12 + name_length + payload_length,
                                package + 12)) {
        std::printf("package signature INVALID\n");
        return 1;
    }
    std::printf("package signature OK; payload=%.*s", payload_length,
                package + 12 + 64 + name_length);
    tls::close();
    return 0;
}
