#!/usr/bin/env python3
"""Independent host-side tests for FalconFS v1 disk format + recovery."""

from __future__ import annotations

import os
import struct
import sys
import tempfile
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from mkfs_falconfs import (
    COMMIT_MAGIC,
    LOG_START,
    RECORD_MAGIC,
    SECTOR_SIZE,
    SUPER_MAGIC,
    VERSION,
    mkfs_falconfs,
)

FILE = 1
DIR = 2
DELETE = 3
NAME_OFF = 32
NAME_MAX = 480
PAYLOAD_CRC_OFF = 20
HEADER_CRC_OFF = 24
PAYLOAD_LBA_OFF = -1  # not on disk; returned by scan

sys_dir = Path(__file__).resolve().parents[1]


def aligned(length: int) -> int:
    return (length + SECTOR_SIZE - 1) // SECTOR_SIZE * SECTOR_SIZE


def make_header(kind: int, name: str, data_len: int, seq: int,
                payload_crc: int) -> bytes:
    header = bytearray(SECTOR_SIZE)
    name_bytes = name.encode("utf-8")
    assert len(name_bytes) < NAME_MAX
    struct.pack_into("<IIIIIIII", header, 0,
                     RECORD_MAGIC, kind, len(name_bytes), data_len, seq,
                     payload_crc, 0, 0)
    header[NAME_OFF:NAME_OFF + len(name_bytes)] = name_bytes
    checksum = zlib.crc32(header)
    struct.pack_into("<I", header, HEADER_CRC_OFF, checksum)
    return bytes(header)


def scan(image: bytes | bytearray) -> tuple[list[tuple], int, int]:
    """Return (events, log_end, last_seq); stop at invalid/incomplete tail."""
    events: list[tuple] = []
    pos = LOG_START
    seq_last = 0
    total_sectors = len(image) // SECTOR_SIZE

    while pos + 1 < total_sectors:
        header_start = pos * SECTOR_SIZE
        header = bytearray(image[header_start:header_start + SECTOR_SIZE])
        if len(header) < SECTOR_SIZE or struct.unpack_from("<I", header, 0)[0] != RECORD_MAGIC:
            break
        saved_header_crc = struct.unpack_from("<I", header, HEADER_CRC_OFF)[0]
        header_crc_zero = bytearray(header)
        struct.pack_into("<I", header_crc_zero, HEADER_CRC_OFF, 0)
        if zlib.crc32(header_crc_zero) != saved_header_crc:
            break

        kind, name_len, data_len, seq = struct.unpack_from("<IIII", header, 4)
        name_len = struct.unpack_from("<I", header, 8)[0]
        data_len = struct.unpack_from("<I", header, 12)[0]
        seq = struct.unpack_from("<I", header, 16)[0]
        payload_crc = struct.unpack_from("<I", header, PAYLOAD_CRC_OFF)[0]
        kind = struct.unpack_from("<I", header, 4)[0]
        if name_len == 0 or name_len >= NAME_MAX or header[NAME_OFF + name_len] != 0:
            break
        if kind not in (FILE, DIR, DELETE): break
        if kind != FILE and data_len != 0: break
        if kind != FILE:
            payload_sectors = 0
        else:
            payload_sectors = (data_len + SECTOR_SIZE - 1) // SECTOR_SIZE
        if kind == FILE and payload_crc == 0 and data_len != 0: break
        name = bytes(header[NAME_OFF:NAME_OFF + name_len]).decode("utf-8")
        padded_len = payload_sectors * SECTOR_SIZE
        payload_lba = pos + 1
        commit_pos = payload_lba + payload_sectors
        if commit_pos + 1 > total_sectors: break

        payload_padded = bytearray(padded_len)
        if padded_len:
            src = payload_lba * SECTOR_SIZE
            payload_padded[:] = image[src:src + padded_len]
            if zlib.crc32(payload_padded[:data_len]) != payload_crc: break
        if zlib.crc32(bytes(header) + payload_padded) == 0xFFFFFFFF: break

        commit = bytearray(image[commit_pos * SECTOR_SIZE:(commit_pos + 1) * SECTOR_SIZE])
        if len(commit) < SECTOR_SIZE or struct.unpack_from("<I", commit, 0)[0] != COMMIT_MAGIC:
            break
        commit_seq = struct.unpack_from("<I", commit, 4)[0]
        commit_checksum = struct.unpack_from("<I", commit, 8)[0]
        if commit_seq != seq: break
        if commit_checksum != zlib.crc32(bytes(header) + payload_padded): break

        if kind == FILE:
            events.append(("FILE", name, payload_lba, data_len))
        elif kind == DIR:
            events.append(("DIR", name))
        else:
            events.append(("DELETE", name))
        seq_last = seq
        pos = commit_pos + 1

    return events, pos, seq_last


def append_record(image: bytearray, kind: int, name: str,
                  payload: bytes = b"") -> None:
    events, pos, seq_last = scan(image)
    payload_sectors = (len(payload) + SECTOR_SIZE - 1) // SECTOR_SIZE if kind == FILE else 0
    padded = bytearray(payload_sectors * SECTOR_SIZE)
    if kind == FILE and payload:
        padded[:len(payload)] = payload

    header = make_header(kind, name, len(payload) if kind == FILE else 0,
                         seq_last + 1, zlib.crc32(payload) if kind == FILE else 0)
    payload_lba = pos + 1
    payload_byte = payload_lba * SECTOR_SIZE
    commit_lba = payload_lba + payload_sectors
    commit_byte = commit_lba * SECTOR_SIZE
    header_start = pos * SECTOR_SIZE
    image[header_start:header_start + SECTOR_SIZE] = header
    if padded:
        image[payload_byte:payload_byte + len(padded)] = padded
    commit = bytearray(SECTOR_SIZE)
    struct.pack_into("<III", commit, 0, COMMIT_MAGIC, seq_last + 1,
                     zlib.crc32(header + padded))
    image[commit_byte:commit_byte + SECTOR_SIZE] = commit


def main() -> int:
    scratch_root = Path(os.environ.get("FALCON_BUILD", r"E:\falconOS-build"))
    scratch_root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=scratch_root) as td:
        path = Path(td) / "falconfs-test.img"

        # mkfs + confirmation
        try:
            mkfs_falconfs(path, confirm_erase=False)
        except PermissionError:
            pass
        else:
            raise AssertionError("mkfs without confirmation should fail")

        mkfs_falconfs(path, confirm_erase=True)
        raw = path.read_bytes()
        assert len(raw) == 1024 * 1024
        magic, version, sector_size, log_start, _, _ = struct.unpack_from("<IIIIII", raw, 0)
        assert magic == SUPER_MAGIC
        assert version == VERSION
        assert sector_size == SECTOR_SIZE
        assert log_start == LOG_START
        assert raw[SECTOR_SIZE:SECTOR_SIZE * 2] == bytes(SECTOR_SIZE)
        events, pos, seq = scan(raw)
        assert events == [] and pos == LOG_START and seq == 0

        # append committed records
        img = bytearray(raw)
        append_record(img, DIR, "/a")
        append_record(img, DIR, "/a/b")
        append_record(img, FILE, "/a/b/file", b"hello falconfs")
        events, pos, seq = scan(img)
        assert ("DIR", "/a") in events
        assert ("DIR", "/a/b") in events
        file_events = [event for event in events if event[0] == "FILE"]
        assert len(file_events) == 1
        _, name, payload_lba, size = file_events[0]
        assert name == "/a/b/file" and size == len(b"hello falconfs")
        file_pos = payload_lba - 1
        file_header = bytearray(img[file_pos * SECTOR_SIZE:(file_pos + 1) * SECTOR_SIZE])
        saved_crc = struct.unpack_from("<I", file_header, HEADER_CRC_OFF)[0]
        committed_count = len(events)

        # incomplete header at invalid tail
        incomplete_header = bytearray(img)
        incomplete_header[pos * SECTOR_SIZE] = ord("F")
        incomplete_header[pos * SECTOR_SIZE + 1] = ord("L")
        recovered, recovered_pos, _ = scan(incomplete_header)
        assert len(recovered) == committed_count and recovered_pos == pos

        # incomplete payload at invalid tail
        incomplete_payload = bytearray(img)
        payload_hdr = make_header(FILE, "/partial", 100, seq + 1, 123)
        incomplete_payload[pos * SECTOR_SIZE:(pos + 1) * SECTOR_SIZE] = payload_hdr
        incomplete_payload[(pos + 1) * SECTOR_SIZE:(pos + 1) * SECTOR_SIZE + 20] = b"X" * 20
        recovered, recovered_pos, _ = scan(incomplete_payload)
        assert len(recovered) == committed_count and recovered_pos == pos

        # incomplete commit at invalid tail: valid header + payload, partial commit
        incomplete_commit = bytearray(img)
        partial_payload = b"X" * 100
        partial_padded = bytearray(SECTOR_SIZE)
        partial_padded[:len(partial_payload)] = partial_payload
        partial_header = make_header(
            FILE, "/partial", len(partial_payload), seq + 1,
            zlib.crc32(partial_payload),
        )
        incomplete_commit[pos * SECTOR_SIZE:(pos + 1) * SECTOR_SIZE] = partial_header
        incomplete_commit[(pos + 1) * SECTOR_SIZE:(pos + 2) * SECTOR_SIZE] = partial_padded
        partial_commit_lba = pos + 2
        incomplete_commit[
            partial_commit_lba * SECTOR_SIZE:partial_commit_lba * SECTOR_SIZE + 8
        ] = b"FMC1\x00\x00\x00\x00"
        recovered, recovered_pos, _ = scan(incomplete_commit)
        assert len(recovered) == committed_count and recovered_pos == pos

        # append after invalid reuses tail; previously committed remains
        reused = bytearray(img)
        reused[pos * SECTOR_SIZE] = 0xA5
        append_record(reused, FILE, "/recovered", b"ok")
        recovered, _, _ = scan(reused)
        assert len(recovered) == committed_count + 1
        assert any(event[0] == "FILE" and event[1] == "/recovered" for event in recovered)
        assert any(event[0] == "FILE" and event[1] == "/a/b/file" for event in recovered)

        # corrupt committed payload: earlier records survive; later tail stops
        corrupt = bytearray(img)
        corrupt[payload_lba * SECTOR_SIZE + 2] ^= 0xFF
        recovered, _, _ = scan(corrupt)
        assert len(recovered) == committed_count - 1  # file is last; it disappears
        assert ("DIR", "/a/b") in recovered

        # corrupt committed header checksum byte in first record
        corrupt_header = bytearray(img)
        corrupt_header[LOG_START * SECTOR_SIZE + NAME_OFF + 1] ^= 0xFF
        recovered, _, _ = scan(corrupt_header)
        assert recovered == []

        # saved checksum field itself checked
        corrupt_checksum = bytearray(img)
        corrupt_checksum[file_pos * SECTOR_SIZE + HEADER_CRC_OFF] ^= 1
        recovered, _, _ = scan(corrupt_checksum)
        assert len(recovered) == committed_count - 1

        # commit checksum checked
        corrupt_commit = bytearray(img)
        commit_disk_pos = (payload_lba + aligned(size) // SECTOR_SIZE)
        # recompute actual commit sector from scan positions of full scan
        # find file record start `file_pos`, payload size padded
        commit_disk_pos = file_pos + 1 + (size + SECTOR_SIZE - 1) // SECTOR_SIZE
        corrupt_commit[commit_disk_pos * SECTOR_SIZE + 8] ^= 1
        recovered, _, _ = scan(corrupt_commit)
        assert len(recovered) == committed_count - 1

        assert saved_crc != 0
        print("test_falconfs: PASS (mkfs + format + replay + incomplete tails + corruption + reuse)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
