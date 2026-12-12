#include "block.h"
#include "heap.h"
#include "io.h"
#include "lib.h"
#include "m7_selftest.h"
#include "nvme.h"
#include "vfs.h"

namespace {
constexpr char kScratchMagic[] = "FALCON-M6-QEMU-SCRATCH-ONLY";
int failures = 0;
bool scratch_authorized = false;

void check(bool condition, const char* message) {
    if (!condition) {
        serial_write("falconOS: M7 FAIL ");
        serial_write(message);
        serial_write("\n");
        ++failures;
    }
}

bool scratch_marked(BlockDevice* device) {
    if (device == nullptr || device->sector_size != 512) return false;
    if (device->sector_count < 16) return false;
    auto* sector = static_cast<U8*>(kmalloc(512));
    if (sector == nullptr) return false;
    bool ok = block_read(device, 2, sector);
    if (ok) ok = memcmp(sector, kScratchMagic, sizeof(kScratchMagic) - 1) == 0;
    kfree(sector);
    return ok;
}

bool contains_entry(FsDirEntry* entries, U32 count, const char* name,
                    bool is_dir) {
    for (U32 i = 0; i < count; ++i) {
        // list returns basename
        U32 len = 0;
        while (name[len] != '\0') ++len;
        U32 actual_len = 0;
        while (entries[i].name[actual_len] != '\0') ++actual_len;
        if (actual_len != len) continue;
        bool match = true;
        for (U32 j = 0; j < len; ++j)
            if (name[j] != entries[i].name[j]) { match = false; break; }
        if (match && entries[i].is_dir == is_dir) return true;
    }
    return false;
}
}  // namespace

void m7_selftest() {
    BlockDevice* device = block_find("nvme0");
    if (device == nullptr && nvme_init()) device = block_find("nvme0");
    if (device == nullptr) { serial_write("falconOS: M7 FAIL no block device\n"); return; }
    if (!scratch_marked(device)) {
        serial_write("falconOS: M7 scratch refused (no scratch marker); read-only\n");
        return;
    }
    scratch_authorized = true;

    check(!falconfs_format(device, false), "mkfs requires confirmation");
    check(falconfs_format(device, true), "mkfs");
    check(fs_mount(device), "mount");

    FsStat stat;
    check(fs_stat("/", &stat) && stat.exists && stat.is_dir, "root stat");
    check(fs_list("/", nullptr, 0) == 0, "list rejects null");

    check(fs_mkdir("/a"), "mkdir /a");
    check(!fs_mkdir("/a"), "mkdir duplicate rejected");
    check(fs_mkdir("/a/b"), "mkdir nested");
    check(!fs_mkdir("/a/missing/c"), "mkdir missing parent rejected");
    check(!fs_mkdir("/a/.."), "dotdot rejected");
    check(!fs_mkdir("/a//b"), "empty component rejected");
    check(!fs_mkdir("relative"), "relative path rejected");

    check(fs_create("/a/b/file.txt"), "create file");
    check(!fs_create("/a/b/file.txt"), "create duplicate rejected");
    check(!fs_write_file("/a/b/file.txt/x", "x", 1), "file as parent rejected");

    const char* payload = "hello falconfs";
    check(fs_write_file("/a/b/file.txt", payload, 14), "write");
    check(fs_stat("/a/b/file.txt", &stat) && stat.exists && !stat.is_dir &&
              stat.size == 14,
          "stat file");

    U8 readback[64];
    memset(readback, 0, sizeof(readback));
    U32 read_len = 0;
    check(fs_read_file("/a/b/file.txt", readback, sizeof(readback), &read_len) &&
              read_len == 14 && memcmp(readback, payload, 14) == 0,
          "read");

    check(fs_write_file("/a/b/file.txt", "short", 5), "overwrite shorter");
    check(fs_stat("/a/b/file.txt", &stat) && stat.size == 5, "overwrite size");
    memset(readback, 0, sizeof(readback));
    check(fs_read_file("/a/b/file.txt", readback, sizeof(readback), &read_len) &&
              read_len == 5 && memcmp(readback, "short", 5) == 0,
          "overwrite read");

    // larger-than-sector payload + offset reads + cross-page checks
    U8 large[1200];
    for (U32 i = 0; i < sizeof(large); ++i) large[i] = static_cast<U8>(i & 0xFF);
    check(fs_write_file("/a/b/file.txt", large, sizeof(large)), "large write");
    memset(readback, 0, sizeof(readback));
    U32 got = 0;
    check(fs_read_at("/a/b/file.txt", 500, readback, 32, &got) && got == 32,
          "read_at");
    bool contents_ok = true;
    for (U32 i = 0; i < got; ++i)
        if (readback[i] != static_cast<U8>((500 + i) & 0xFF)) contents_ok = false;
    check(contents_ok, "read_at contents");
    memset(readback, 0xFF, sizeof(readback));
    check(fs_read_at("/a/b/file.txt", 5000, readback, 32, &got) && got == 0,
          "read_at EOF");
    check(!fs_delete("/a"), "delete nonempty dir rejected");

    FsDirEntry entries[32];
    memset(entries, 0, sizeof(entries));
    U32 count = fs_list("/a", entries, 32);
    check(contains_entry(entries, count, "b", true), "list immediate dir");
    check(!contains_entry(entries, count, "file.txt", false),
          "list not recursive");
    memset(entries, 0, sizeof(entries));
    count = fs_list("/a/b", entries, 32);
    check(contains_entry(entries, count, "file.txt", false), "list child file");
    memset(entries, 0, sizeof(entries));
    count = fs_list("/", entries, 32);
    check(contains_entry(entries, count, "a", true), "root list child");

    check(fs_delete("/a/b/file.txt"), "delete file");
    check(!fs_stat("/a/b/file.txt", &stat) || !stat.exists, "deleted stat");
    check(fs_delete("/a/b"), "delete empty dir");
    check(fs_delete("/a"), "delete parent dir");
    check(!fs_delete("/a"), "delete missing rejected");

    // Persistence across remount + incomplete-tail recovery.
    check(fs_mkdir("/persist"), "mkdir persist");
    check(fs_write_file("/persist/data", "persisted", 9), "persist write");
    U64 tail = 0;
    // recover current append position from fs_log_end (U32 helper)
    tail = fs_log_end();
    // Add an invalid partial record at the append point, then remount.
    U8 junk[512];
    memset(junk, 0xA5, sizeof(junk));
    check(block_write(device, tail, junk), "inject invalid tail");
    fs_unmount();
    check(fs_mount(device), "remount after invalid tail");
    check(fs_stat("/persist/data", &stat) && stat.exists && stat.size == 9,
          "persist after recover");
    check(fs_read_file("/persist/data", readback, sizeof(readback), &read_len) &&
              read_len == 9 && memcmp(readback, "persisted", 9) == 0,
          "persist read");
    check(fs_write_file("/persist/after", "ok", 2), "append reuses invalid tail");
    fs_unmount();
    check(fs_mount(device), "remount after reused tail");
    check(fs_stat("/persist/after", &stat) && stat.exists && stat.size == 2,
          "reused tail persists");
    check(fs_stat("/persist/data", &stat) && stat.exists && stat.size == 9,
          "old persists after reused tail");

    if (failures == 0) {
        serial_write("falconOS: M7 mkfs OK\n");
        serial_write("falconOS: M7 vfs OK\n");
        serial_write("falconOS: M7 falconfs OK\n");
        serial_write("falconOS: M7 crashsafe OK\n");
        serial_write("falconOS: M7 core OK\n");
    } else {
        serial_write("falconOS: M7 FAILED failures=");
        serial_write_dec((U32)failures);
        serial_write("\n");
    }
    fs_unmount();
}

bool m7_scratch_authorized() { return scratch_authorized; }
