#!/usr/bin/env python3
"""Local TLS 1.3 package server used by the M8 QEMU test.

It uses the deterministic Ed25519 test key from falcon_crypto, serves a small
self-signed certificate over TLS 1.3 (the guest only offers
TLS_CHACHA20_POLY1305_SHA256), and replies to a short request line with a
signed package.  Python's bundled ssl module has no set_ciphersuites() API, so
the suite is selected by the client's single offered suite.
"""

from __future__ import annotations

import os
import socket
import ssl
import sys
import tempfile
import threading
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import falcon_crypto

DEFAULT_PORT = 8443


class TlsPackageServer:
    def __init__(self, port: int = DEFAULT_PORT) -> None:
        self.port = port
        self._directory = tempfile.TemporaryDirectory()
        cert_path = os.path.join(self._directory.name, "server.crt")
        key_path = os.path.join(self._directory.name, "server.key")
        with open(cert_path, "wb") as handle:
            handle.write(falcon_crypto.cert_pem(falcon_crypto.TEST_SEED))
        with open(key_path, "wb") as handle:
            handle.write(falcon_crypto.key_pem(falcon_crypto.TEST_SEED))

        self.context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.context.minimum_version = ssl.TLSVersion.TLSv1_3
        self.context.maximum_version = ssl.TLSVersion.TLSv1_3
        self.context.options |= ssl.OP_NO_TICKET
        self.context.load_cert_chain(cert_path, key_path)

        self.package = falcon_crypto.build_package(
            "m8.txt", b"TLS 1.3 signed package\n", falcon_crypto.TEST_SEED
        )
        self.tampered = bytearray(self.package)
        self.tampered[-1] ^= 0x01

        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", port))
        self.sock.listen(4)
        self.connections = 0
        threading.Thread(target=self._loop, daemon=True).start()

    def _loop(self) -> None:
        while True:
            try:
                connection, _ = self.sock.accept()
            except OSError:
                return
            threading.Thread(
                target=self._handle, args=(connection,), daemon=True
            ).start()

    def _handle(self, connection: socket.socket) -> None:
        try:
            connection.settimeout(20)
            with self.context.wrap_socket(connection, server_side=True) as tls:
                self.connections += 1
                request = b""
                while not request.endswith(b"\n") and len(request) < 256:
                    chunk = tls.recv(256)
                    if not chunk:
                        break
                    request += chunk
                print(
                    f"tls_test_server: {tls.version()} "
                    f"{tls.cipher()[0]} request={request!r}",
                    flush=True,
                )
                payload = (
                    bytes(self.tampered)
                    if request.strip().upper() == b"TAMPER"
                    else self.package
                )
                tls.sendall(payload)
        except (ssl.SSLError, OSError) as exc:
            print(f"tls_test_server: connection error: {exc}", flush=True)
        finally:
            try:
                connection.close()
            except OSError:
                pass


def main() -> int:
    port = int(os.environ.get("M8_TLS_PORT", DEFAULT_PORT))
    server = TlsPackageServer(port)
    print(f"tls_test_server: listening on 127.0.0.1:{port}", flush=True)
    print(
        "tls_test_server: pinned public key "
        + falcon_crypto.TEST_PUBLIC.hex(),
        flush=True,
    )
    try:
        threading.Event().wait()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
