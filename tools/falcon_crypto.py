#!/usr/bin/env python3
"""Test-only Ed25519 + X.509 helpers for M8.

This is not a general crypto library.  It exists so the automated test can
create a deterministic Ed25519 server certificate (for the TLS 1.3 test) and
sign package fixtures with the key the kernel pins.  Python has no
`cryptography` module in the bundled interpreter, so Ed25519 signing is
implemented directly from RFC 8032 using Python integers.
"""

from __future__ import annotations

import base64
import hashlib
import struct

P = 2**255 - 19
L = 2**252 + 27742317777372353535851937790883648493
D = (-121665 * pow(121666, P - 2, P)) % P
I = pow(2, (P - 1) // 4, P)


def _inv(x: int) -> int:
    return pow(x, P - 2, P)


def _recover_x(y: int) -> int:
    x2 = (y * y - 1) * _inv(D * y * y + 1) % P
    x = pow(x2, (P + 3) // 8, P)
    if (x * x - x2) % P:
        x = x * I % P
    if x & 1:
        x = P - x
    return x


BY = 4 * _inv(5) % P
BX = _recover_x(BY)
B = (BX, BY)


def _add(a: tuple[int, int], b: tuple[int, int]) -> tuple[int, int]:
    x1, y1 = a
    x2, y2 = b
    den = D * x1 * x2 * y1 * y2 % P
    return ((x1 * y2 + x2 * y1) * _inv(1 + den) % P,
            (y1 * y2 + x1 * x2) * _inv(1 - den) % P)


def _mul(point: tuple[int, int], scalar: int) -> tuple[int, int]:
    result = (0, 1)
    addend = point
    while scalar:
        if scalar & 1:
            result = _add(result, addend)
        addend = _add(addend, addend)
        scalar >>= 1
    return result


def _encode(point: tuple[int, int]) -> bytes:
    x, y = point
    data = bytearray(y.to_bytes(32, "little"))
    data[31] |= (x & 1) << 7
    return bytes(data)


def _expand(seed: bytes) -> tuple[int, bytes]:
    digest = hashlib.sha512(seed).digest()
    scalar = int.from_bytes(digest[:32], "little")
    scalar &= (1 << 254) - 8
    scalar |= 1 << 254
    return scalar, digest[32:]


def public_key(seed: bytes) -> bytes:
    scalar, _ = _expand(seed)
    return _encode(_mul(B, scalar))


def sign(seed: bytes, message: bytes) -> bytes:
    scalar, prefix = _expand(seed)
    r = int.from_bytes(hashlib.sha512(prefix + message).digest(), "little") % L
    big_r = _mul(B, r)
    challenge = int.from_bytes(
        hashlib.sha512(_encode(big_r) + public_key(seed) + message).digest(),
        "little") % L
    s = (r + challenge * scalar) % L
    return _encode(big_r) + s.to_bytes(32, "little")


# ------------------------------- DER -----------------------------------

def _der_length(length: int) -> bytes:
    if length < 0x80:
        return bytes([length])
    encoded = length.to_bytes((length.bit_length() + 7) // 8, "big")
    return bytes([0x80 | len(encoded)]) + encoded


def der(tag: int, content: bytes) -> bytes:
    return bytes([tag]) + _der_length(len(content)) + content


def der_int(value: int) -> bytes:
    if value == 0:
        return der(0x02, b"\x00")
    data = value.to_bytes((value.bit_length() + 7) // 8, "big")
    if data[0] & 0x80:
        data = b"\x00" + data
    return der(0x02, data)


def der_oid(dotted: str) -> bytes:
    parts = [int(part) for part in dotted.split(".")]
    body = bytearray([parts[0] * 40 + parts[1]])
    for part in parts[2:]:
        chunk = []
        while True:
            chunk.append(part & 0x7F)
            part >>= 7
            if not part:
                break
        for index in range(len(chunk) - 1, -1, -1):
            body.append(chunk[index] | (0x80 if index else 0))
    return der(0x06, bytes(body))


OID_ED25519 = "1.3.101.112"
OID_CN = "2.5.4.3"
OID_SAN = "2.5.29.17"
OID_BASIC = "2.5.29.19"


def _name(cn: str) -> bytes:
    return der(0x30, der(0x31, der(0x30,
                                    der_oid(OID_CN) + der(0x0C, cn.encode()))))


def _algorithm_ed25519() -> bytes:
    return der(0x30, der_oid(OID_ED25519))


def _spki(public: bytes) -> bytes:
    return der(0x30, _algorithm_ed25519() + der(0x03, b"\x00" + public))


def _extension(oid: str, critical: bool, value: bytes) -> bytes:
    parts = der_oid(oid)
    if critical:
        parts += der(0x01, b"\xff")
    parts += der(0x04, value)
    return der(0x30, parts)


def _san(value: str, ip: str) -> bytes:
    names = der(0x82, value.encode())
    names += der(0x87, bytes(int(part) for part in ip.split(".")))
    return der(0x30, names)


def self_signed_cert(seed: bytes, cn: str = "falcon.test",
                     ip: str = "10.0.2.2") -> bytes:
    public = public_key(seed)
    serial = int.from_bytes(hashlib.sha256(public).digest()[:8], "big")
    issuer = _name(cn)
    validity = der(0x30, der(0x17, b"200101000000Z") +
                   der(0x17, b"400101000000Z"))
    extensions = der(0xA3, der(0x30,
        _extension(OID_BASIC, True, der(0x30, der(0x01, b"\xff"))) +
        _extension(OID_SAN, False, _san(cn, ip))))
    tbs = der(0x30,
              der(0xA0, der_int(2)) +
              der_int(serial) +
              _algorithm_ed25519() +
              issuer +
              validity +
              issuer +
              _spki(public) +
              extensions)
    signature = sign(seed, tbs)
    return der(0x30, tbs + _algorithm_ed25519() +
               der(0x03, b"\x00" + signature))


def _pem(label: str, data: bytes) -> bytes:
    encoded = base64.b64encode(data).decode()
    lines = [encoded[i:i + 64] for i in range(0, len(encoded), 64)]
    return (f"-----BEGIN {label}-----\n" + "\n".join(lines) +
            f"\n-----END {label}-----\n").encode()


def cert_pem(seed: bytes, cn: str = "falcon.test",
             ip: str = "10.0.2.2") -> bytes:
    return _pem("CERTIFICATE", self_signed_cert(seed, cn, ip))


def key_pem(seed: bytes) -> bytes:
    # RFC 8410 PKCS#8: OCTET STRING containing a 32-byte CurvePrivateKey.
    inner = der(0x04, seed)
    private_key_info = der(0x30,
                           der_int(0) +
                           _algorithm_ed25519() +
                           der(0x04, inner))
    return _pem("PRIVATE KEY", private_key_info)


# ---------------------------- packages ---------------------------------

PACKAGE_MAGIC = b"PKG1"
PACKAGE_VERSION = 1


def build_package(name: str, payload: bytes, seed: bytes) -> bytes:
    name_bytes = name.encode()
    header = PACKAGE_MAGIC + struct.pack("<HHI", PACKAGE_VERSION,
                                         len(name_bytes), len(payload))
    signed = header + name_bytes + payload
    return header + sign(seed, signed) + name_bytes + payload


TEST_SEED = hashlib.sha256(b"falconOS M8 test key").digest()
TEST_PUBLIC = public_key(TEST_SEED)


def main() -> int:
    print("test seed   :", TEST_SEED.hex())
    print("test public :", TEST_PUBLIC.hex())
    print("cert bytes  :", len(self_signed_cert(TEST_SEED)))
    print("package     :", build_package("m8.txt", b"hello m8", TEST_SEED).hex())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
