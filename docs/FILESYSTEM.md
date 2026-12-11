# FalconFS v1 — append-only crash-safe log filesystem

FalconFS v1 is a small filesystem for one mounted block device. It is not
FAT, not ext, not POSIX-complete. Its purpose is a written, testable format
with atomic appends and recovery from incomplete tails. No real disk image is
written except explicitly marked scratch in tests.

## Device + block requirements

- Block size: **512 bytes**.
- Sector count: enough for superblock + log + payload.
- Sectors are addressed logically; no partitioning in FalconFS itself.
- Endianness: **little-endian**.
- The whole filesystem occupies one partition/device; no journaling on top of
  FAT; no snapshots; no compression; no encryption.

## Layout

```
Sector 0: Superblock
Sector 1: first log record header (if any)
...       append-only log
```

### Superblock (512 bytes)

```c
struct Superblock {
    uint32_t magic;          // 0x31465346  "FSF1" (FalconFS1)
    uint32_t version;        // 1
    uint32_t block_size;     // 512
    uint32_t log_start;      // 1
    uint32_t log_limit;      // total sectors (exclusive)
    uint32_t reserved[122];  // zero
};
```

### Log records

Every record starts on a sector boundary.

```c
struct RecordHeader {       // one 512-byte sector
    uint32_t magic;          // 0x314C5246  "FLR1"
    uint32_t type;           // see record types
    uint32_t name_len;       // bytes excluding NUL, <= 479
    uint32_t data_len;       // payload bytes; 0 for non-file
    uint32_t seq;            // monotonic record sequence, starts at 1
    uint32_t payload_crc32;  // CRC32 of payload bytes; 0 when no payload
    uint32_t header_crc32;   // CRC32 of header with header_crc32=0
    uint32_t reserved;       // zero
    char     name[480];      // NUL-terminated normalized absolute path
};
```

**Layout of one record**

```
[ RecordHeader                      512 bytes ]
[ payload[payload_len]              padded up to 512-byte sector boundary ]
[ RecordCommit                      512 bytes ]
```

```c
struct RecordCommit {       // one 512-byte sector
    uint32_t magic;          // 0x31434D43  "FMC1"
    uint32_t seq;            // same seq as header
    uint32_t checksum;       // CRC32(header sector || payload bytes ||
                             //       payload padding to sector boundary)
    uint32_t reserved[125];  // zero
};
```

The commit checksum covers the full header sector, the full padded payload,
and the commit checksum field itself is not included. Because `header_crc32`
is inside the header, the commit checksum transitively covers the header
checksum. `payload_crc32` independently verifies unpadded payload bytes.

**Record types**

```
1  FILE   create/overwrite regular file at `name`, payload = file contents
2  DIR    create directory at `name`, no payload
3  DELETE delete file or empty directory at `name`, no payload
```

**Names**

- Absolute normalized POSIX-style paths, `/` root, components separated by
  `/`, no `.` or `..`, no trailing `/` except root, no empty components.
- `/` cannot be created or deleted; `/` always exists as a directory.
- Component length ≤ 63; full path length ≤ 479.
- No symlinks, hard links, permissions, ownership, timestamps, extended
  attributes. Names are case-sensitive.
- `FILE` requires parent directory. `DIR` requires parent directory.
- Cannot create duplicate names; `FILE` replaces an existing *file* with the
  same name (a `FILE` record for it is appended; the older version remains in
  the log). Overwriting a directory with `FILE`, or `DIR` where anything
  exists, fails. `FILE` `create` and `write` both append `FILE`; truncation
  is `FILE` with shorter payload.
- `DELETE` removes a file or an empty directory. `DELETE` for a directory
  requires no remaining children. `DELETE` for a missing name fails.

## Replay + VFS semantic rules

On mount, replay valid committed records in log order into an in-memory
namespace table:

```
/                      implicit root directory
current view per name  latest committed event wins
```

- `FILE` on an existing file replaces its current `data_len`,
  `payload_lba`, and contents reference; `FILE` on `/name` root file is ok.
- `FILE` on an existing directory fails *for append*, but a malformed
  record would be rejected; valid committed logs are assumed produced by
  `mkfs`/FS writes. Recovery replays only committed valid records.
- `DIR` adds a directory if absent and no file has that name.
- `DELETE` removes current name if requirements hold.
- Reading a file reads its latest committed payload; reads beyond EOF return
  short data; reads at EOF return 0.
- `list` returns immediate children only; order is creation order, not
  sorted, not stable across deletions. `stat` returns type + size.

## Append + commit protocol

`append_record(type,name,payload)`:

1. `recover_scan()` finds `log_end`: the sector after the last complete,
   checksummed, committed record. Any incomplete tail or invalid tail stops
   replay; `log_end` points at its first sector. `mkfs` creates an empty log
   by making sector `log_start` invalid; it need not zero the rest of disk.
2. Write a zeroed `RecordHeader`, fill fields, compute `header_crc32`, write
   header sector.
3. Write `payload`, padded with zeros to a sector boundary, if any.
4. Build `RecordCommit`, compute `checksum` over header sector + padded
   payload, write commit sector.
5. Only after commit is written is the record visible. The in-memory view is
   updated only after verifying committed readback. `log_end` advances.

A crash at any earlier point leaves an incomplete tail which `recover_scan`
ignores; a later append reuses `log_end`. A crash after commit but before
in-memory update recovers from disk. A crash after some payload sectors but
before commit ignores the partial record. Because records are append-only,
a valid committed record cannot be made invalid by a later incomplete append;
only an incomplete tail is discarded. Power-loss persistence of physical
media itself (flushes, media caches) is outside this v1 proof; QEMU block
writes are checked for API success + readback where tested.

## `mkfs`

`falconfs_format(device, confirm_erase=true)`:

1. Require explicit `confirm_erase=true`.
2. Require device sector size 512 + sufficient space.
3. **Caller must separately prove media is scratch.** Kernel tests require
   `FALCON-M6-QEMU-SCRATCH-ONLY` at LBA2 before calling; no automatic
   real-disk probing.
4. Write zeroed superblock fields except magic/version/log_start/log_limit;
   set superblock magic + version; make `log_start` invalid/zero; leave
   payload area untouched. Empty `log` means `recover_scan` returns
   `log_end=log_start`, `seq=0`, no named nodes.
5. Fail (and leave `mounted=false`) on any block read/write error.

`tools/mkfs_falconfs.py <scratch-image>` creates a new *file* scratch
image, requires `--confirm-erase`, writes an empty FalconFS image; it never
opens a real block device.

## Crash-safety test requirements (host + QEMU)

A test must verify:

1. `mkfs`; mount; empty root listing; root stat directory.
2. `mkdir /a`; `mkdir /a/b`; write `/a/b/file` (`/a/b` exists); read back;
   overwrite shorter + longer; list immediate children; delete file; delete
   empty dirs; stat/missing errors; path rejection; no duplicate.
3. Remount reconstruction; latest overwrite wins; delete tombstones win;
   listing + reads survive; sequence monotonic.
4. Incomplete header tail → mount recovers; incomplete payload tail →
   mount recovers; incomplete commit tail → mount recovers; junk bytes in
   incomplete tail are not panic; append after recover reuses tail; previously
   committed records remain.
5. Corrupt a byte in a *committed* payload or header or commit → that record
   and anything after it are not replayed; earlier committed records remain.
   Corrupt incomplete tail → ignored.
6. `mkfs` requires explicit erase confirmation.

## Deliberately not here in FalconFS v1

- Garbage collection / log compaction / free-space reuse. Space grows;
  `log_end` only moves forward. Deleting + recreating appends tombstones;
  overwriting a file does not shrink disk usage.
- Concurrent writers; one kernel thread; no locks across CPUs.
- Real power-failure testing; no physical cache flush guarantee.
- Partitions inside FalconFS itself: the FS still occupies one
  partition/device and knows nothing about GPT. Partitioning is done by
  callers: M7b `tools/installer.py` (host scratch GPT + FAT16 ESP) and M7c
  `kernel/m7_installer.cpp` (in-kernel GPT + FAT32 ESP + FalconFS partition
  on marked QEMU scratch only).
- A general userland FS API: M7c adds only the installer demo syscalls
  `SYS_FS_MOUNT/WRITE/READ/MKDIR/LIST` and shell verbs
  `fsmount/fswrite/fscat/fsmkdir/fsls`. No `open/close/exec/fork/pipe/mmap/
  stat/readdir/unlink/rename/poll`, no FD table, no general userland FS.
- FAT32 *read* or update after install. The kernel FAT32 code is a
  formatter/populator for the ESP only; `tools/mkfat.py` remains a *build*
  tool for the FAT16 ISO ESP, and `mkfs_falconfs.py` is separate.
