#include "vfs.h"
#include "block.h"
#include "heap.h"
#include "lib.h"

namespace {
constexpr U32 kRecordFile = 1;
constexpr U32 kRecordDir = 2;
constexpr U32 kRecordDelete = 3;

constexpr U32 kSuperMagic = 0x31465346;   // "FSF1"
constexpr U32 kRecordMagic = 0x314C5246;  // "FLR1"
constexpr U32 kCommitMagic = 0x31434D43;  // "FMC1"
constexpr U32 kVersion = 1;
constexpr U32 kLogStart = 1;

constexpr U32 kSectorSize = kFsSectorSize;
constexpr U32 kHeaderSize = kSectorSize;

constexpr U32 kHdrMagic = 0;
constexpr U32 kHdrType = 4;
constexpr U32 kHdrNameLen = 8;
constexpr U32 kHdrDataLen = 12;
constexpr U32 kHdrSeq = 16;
constexpr U32 kHdrPayloadCrc = 20;
constexpr U32 kHdrHeaderCrc = 24;
constexpr U32 kHdrReserved = 28;
constexpr U32 kHdrName = 32;

constexpr U32 kCommitMagicOff = 0;
constexpr U32 kCommitSeqOff = 4;
constexpr U32 kCommitChecksumOff = 8;

struct Node {
    bool active;
    bool is_dir;
    char path[kFsNameMax];
    U32 size;
    U64 payload_lba;
    U32 seq;
};

BlockDevice* g_device = nullptr;
bool g_mounted = false;
Node g_nodes[kFsNodeMax];
U32 g_node_count = 0;
U64 g_log_end = kLogStart;
U32 g_seq = 0;

/* ------------------------------ basic -------------------------------- */

void put32(U8* out, U32 value) {
    out[0] = static_cast<U8>(value & 0xFF);
    out[1] = static_cast<U8>((value >> 8) & 0xFF);
    out[2] = static_cast<U8>((value >> 16) & 0xFF);
    out[3] = static_cast<U8>((value >> 24) & 0xFF);
}

U32 get32(const U8* in) {
    return static_cast<U32>(in[0]) | (static_cast<U32>(in[1]) << 8) |
           (static_cast<U32>(in[2]) << 16) | (static_cast<U32>(in[3]) << 24);
}

U32 string_length(const char* s) {
    U32 len = 0;
    while (s[len] != '\0') ++len;
    return len;
}

void copy_string(char* dest, const char* src, U32 max) {
    if (max == 0) return;
    U32 i = 0;
    while (i + 1 < max && src[i] != '\0') { dest[i] = src[i]; ++i; }
    dest[i] = '\0';
}

bool equals(const char* a, const char* b) {
    while (*a != '\0' && *b != '\0') { if (*a++ != *b++) return false; }
    return *a == *b;
}

bool read_sector(U64 lba, void* buffer) { return block_read(g_device, lba, buffer); }
bool write_sector(U64 lba, const void* buffer) { return block_write(g_device, lba, buffer); }

/* ------------------------------ CRC32 -------------------------------- */

U32 crc32_update(U32 state, const U8* data, U32 length) {
    for (U32 i = 0; i < length; ++i) {
        state ^= data[i];
        for (U32 bit = 0; bit < 8; ++bit)
            state = (state >> 1) ^ (0xEDB88320u & (0u - (state & 1u)));
    }
    return state;
}

U32 crc32(const U8* data, U32 length) {
    return ~crc32_update(0xFFFFFFFFu, data, length);
}

/* ------------------------------ paths -------------------------------- */

bool valid_component(const char* start, U32 length) {
    if (length == 0 || length > kFsComponentMax) return false;
    if (length == 1 && start[0] == '.') return false;
    if (length == 2 && start[0] == '.' && start[1] == '.') return false;
    return true;
}

bool validate_path_impl(const char* path) {
    if (path == nullptr || path[0] != '/') return false;
    const U32 len = string_length(path);
    if (len >= kFsNameMax) return false;
    if (len == 1) return true;
    if (path[len - 1] == '/') return false;

    U32 pos = 1;
    while (pos < len) {
        const U32 start = pos;
        while (pos < len && path[pos] != '/') ++pos;
        if (!valid_component(path + start, pos - start)) return false;
        if (pos < len && path[pos] == '/') {
            ++pos;
            if (pos >= len) return false;
        }
    }
    return true;
}

bool parent_path(const char* path, char* out) {
    if (equals(path, "/")) return false;
    const U32 len = string_length(path);
    U32 last_slash = 0;
    bool found = false;
    for (U32 i = 0; i < len; ++i) {
        if (path[i] == '/') { last_slash = i; found = true; }
    }
    if (!found) return false;
    if (last_slash == 0) { copy_string(out, "/", kFsNameMax); return true; }
    if (last_slash >= kFsNameMax) return false;
    memcpy(out, path, last_slash);
    out[last_slash] = '\0';
    return true;
}

const char* base_name(const char* path) {
    const char* name = path;
    for (const char* p = path; *p != '\0'; ++p)
        if (*p == '/') name = p + 1;
    return name;
}

bool has_prefix_component(const char* path, const char* directory) {
    const U32 len = string_length(directory);
    if (len == 1 && directory[0] == '/') return path[0] == '/' && path[1] != '\0';
    for (U32 i = 0; i < len; ++i) if (path[i] != directory[i]) return false;
    return path[len] == '/';
}

/* ------------------------------ nodes -------------------------------- */

Node* find_node(const char* path) {
    for (U32 i = 0; i < kFsNodeMax; ++i)
        if (g_nodes[i].active && equals(g_nodes[i].path, path)) return &g_nodes[i];
    return nullptr;
}

Node* root_node() { return &g_nodes[0]; }

Node* alloc_node() {
    for (U32 i = 1; i < kFsNodeMax; ++i)
        if (!g_nodes[i].active) return &g_nodes[i];
    return nullptr;
}

bool parent_exists_dir(const char* path) {
    char parent[kFsNameMax];
    if (!parent_path(path, parent)) return false;
    Node* node = find_node(parent);
    return node != nullptr && node->is_dir;
}

bool name_taken(const char* path) { return find_node(path) != nullptr; }

bool apply_file(const char* name, U64 payload_lba, U32 size, U32 seq) {
    Node* node = find_node(name);
    if (node == nullptr) { node = alloc_node(); if (node == nullptr) return false; }
    else if (node->is_dir) return false;
    node->active = true;
    node->is_dir = false;
    copy_string(node->path, name, kFsNameMax);
    node->size = size;
    node->payload_lba = payload_lba;
    node->seq = seq;
    return true;
}

bool apply_dir(const char* name, U32 seq) {
    Node* node = find_node(name);
    if (node == nullptr) { node = alloc_node(); if (node == nullptr) return false; }
    else if (!node->is_dir) return false;
    node->active = true;
    node->is_dir = true;
    copy_string(node->path, name, kFsNameMax);
    node->size = 0;
    node->payload_lba = 0;
    node->seq = seq;
    return true;
}

bool apply_delete(const char* name) {
    Node* node = find_node(name);
    if (node == nullptr || node == root_node()) return false;
    node->active = false;
    node->size = 0;
    node->payload_lba = 0;
    return true;
}

bool dir_is_empty(const char* name) {
    if (equals(name, "/")) {
        for (U32 i = 1; i < kFsNodeMax; ++i)
            if (g_nodes[i].active) return false;
        return true;
    }
    for (U32 i = 1; i < kFsNodeMax; ++i)
        if (g_nodes[i].active && has_prefix_component(g_nodes[i].path, name))
            return false;
    return true;
}

/* ------------------------------ scan --------------------------------- */

bool verify_header_checksum(U8* header) {
    const U32 saved = get32(header + kHdrHeaderCrc);
    put32(header + kHdrHeaderCrc, 0);
    const U32 actual = crc32(header, kHeaderSize);
    put32(header + kHdrHeaderCrc, saved);
    return saved == actual;
}

void reset_nodes() {
    memset(g_nodes, 0, sizeof(g_nodes));
    copy_string(root_node()->path, "/", kFsNameMax);
    root_node()->active = true;
    root_node()->is_dir = true;
    g_node_count = 1;
    g_log_end = kLogStart;
    g_seq = 0;
}

void scan_log() {
    reset_nodes();
    if (g_device == nullptr || !g_device->active) return;
    if (g_device->sector_size != kSectorSize) return;

    const U64 log_limit = g_device->sector_count;
    U64 pos = kLogStart;
    U8 header[kSectorSize];
    U8 commit[kSectorSize];

    while (pos + 1 < log_limit) {
        if (!read_sector(pos, header)) break;
        if (get32(header + kHdrMagic) != kRecordMagic) break;
        if (get32(header + kHdrReserved) != 0) break;
        if (!verify_header_checksum(header)) break;

        const U32 type = get32(header + kHdrType);
        const U32 name_len = get32(header + kHdrNameLen);
        const U32 data_len = get32(header + kHdrDataLen);
        const U32 seq = get32(header + kHdrSeq);
        const U32 payload_crc = get32(header + kHdrPayloadCrc);
        if (name_len == 0 || name_len >= kFsNameMax) break;
        if (header[kHdrName + name_len] != '\0') break;
        if (type != kRecordFile && type != kRecordDir && type != kRecordDelete)
            break;
        if (type != kRecordFile && data_len != 0) break;
        if (data_len == 0xFFFFFFFFu) break;
        if (data_len + kSectorSize - 1 < data_len) break;

        const char* name = reinterpret_cast<const char*>(header + kHdrName);
        if (!validate_path_impl(name) || equals(name, "/")) break;

        const U32 payload_sectors =
            type == kRecordFile ? (data_len + kSectorSize - 1) / kSectorSize : 0;
        const U32 padded_len = payload_sectors * kSectorSize;
        const U64 payload_lba = pos + 1;
        const U64 commit_pos = payload_lba + payload_sectors;
        if (commit_pos + 1 > log_limit) break;

        U8* padded = nullptr;
        if (payload_sectors != 0) {
            padded = static_cast<U8*>(kmalloc(padded_len));
            if (padded == nullptr) break;
            memset(padded, 0, padded_len);
            bool read_ok = true;
            for (U32 s = 0; s < payload_sectors; ++s) {
                if (!read_sector(payload_lba + s, padded + s * kSectorSize)) {
                    read_ok = false; break;
                }
            }
            if (!read_ok) { kfree(padded); break; }
            if (crc32(padded, data_len) != payload_crc) { kfree(padded); break; }
        }

        if (!read_sector(commit_pos, commit)) { if (padded) kfree(padded); break; }
        if (get32(commit + kCommitMagicOff) != kCommitMagic) { if (padded) kfree(padded); break; }
        if (get32(commit + kCommitSeqOff) != seq) { if (padded) kfree(padded); break; }

        U32 state = crc32_update(0xFFFFFFFFu, header, kHeaderSize);
        if (padded_len != 0) state = crc32_update(state, padded, padded_len);
        const U32 computed_commit = ~state;
        const U32 saved_commit = get32(commit + kCommitChecksumOff);
        if (padded) kfree(padded);
        if (saved_commit != computed_commit) break;

        if (type == kRecordFile) apply_file(name, payload_lba, data_len, seq);
        else if (type == kRecordDir) apply_dir(name, seq);
        else apply_delete(name);

        g_seq = seq;
        pos = commit_pos + 1;
    }

    g_log_end = pos;
    U32 count = 0;
    for (U32 i = 0; i < kFsNodeMax; ++i) if (g_nodes[i].active) ++count;
    g_node_count = count;
}

/* ------------------------------ append ------------------------------- */

bool append_record(U32 type, const char* name, const void* payload_data,
                   U32 payload_len) {
    if (!g_mounted || g_device == nullptr) return false;
    if (name == nullptr || !validate_path_impl(name) || equals(name, "/")) return false;
    if (type != kRecordFile && type != kRecordDir && type != kRecordDelete) return false;
    if (type != kRecordFile && payload_len != 0) return false;
    if (type == kRecordFile && payload_len != 0 && payload_data == nullptr) return false;
    if (payload_len == 0xFFFFFFFFu || payload_len + kSectorSize - 1 < payload_len)
        return false;

    const U32 name_len = string_length(name);
    if (name_len == 0 || name_len >= kFsNameMax) return false;

    scan_log();

    const U32 payload_sectors =
        type == kRecordFile ? (payload_len + kSectorSize - 1) / kSectorSize : 0;
    const U32 padded_len = payload_sectors * kSectorSize;
    const U64 record_sectors = 1 + payload_sectors + 1;
    const U64 log_limit = g_device->sector_count;
    if (g_log_end + record_sectors > log_limit) return false;

    U8* padded = nullptr;
    if (padded_len != 0) {
        padded = static_cast<U8*>(kmalloc(padded_len));
        if (padded == nullptr) return false;
        memset(padded, 0, padded_len);
        if (payload_len != 0) memcpy(padded, payload_data, payload_len);
    }

    U8 header[kSectorSize];
    memset(header, 0, sizeof(header));
    put32(header + kHdrMagic, kRecordMagic);
    put32(header + kHdrType, type);
    put32(header + kHdrNameLen, name_len);
    put32(header + kHdrDataLen, type == kRecordFile ? payload_len : 0);
    const U32 seq = g_seq + 1;
    put32(header + kHdrSeq, seq);
    put32(header + kHdrPayloadCrc,
          type == kRecordFile && payload_len != 0
              ? crc32(static_cast<const U8*>(payload_data), payload_len)
              : 0);
    memcpy(header + kHdrName, name, name_len);
    header[kHdrName + name_len] = '\0';

    put32(header + kHdrHeaderCrc, 0);
    put32(header + kHdrHeaderCrc, crc32(header, kHeaderSize));

    U32 state = crc32_update(0xFFFFFFFFu, header, kHeaderSize);
    if (padded_len != 0) state = crc32_update(state, padded, padded_len);
    const U32 commit_checksum = ~state;

    U8 commit[kSectorSize];
    memset(commit, 0, sizeof(commit));
    put32(commit + kCommitMagicOff, kCommitMagic);
    put32(commit + kCommitSeqOff, seq);
    put32(commit + kCommitChecksumOff, commit_checksum);

    const U64 record_start = g_log_end;
    bool ok = write_sector(record_start, header);
    const U64 payload_lba = record_start + 1;
    if (ok && padded_len != 0) {
        for (U32 s = 0; s < payload_sectors && ok; ++s)
            ok = write_sector(payload_lba + s, padded + s * kSectorSize);
    }
    if (ok) ok = write_sector(payload_lba + payload_sectors, commit);

    if (padded) kfree(padded);
    if (!ok) { scan_log(); return false; }

    scan_log();
    return true;
}
}  // namespace

/* ------------------------------ path API ----------------------------- */

bool fs_validate_path(const char* path) { return validate_path_impl(path); }

/* ------------------------------ mkfs + mount ------------------------- */

bool falconfs_format(BlockDevice* device, bool confirm_erase) {
    if (!confirm_erase || device == nullptr || !device->active) return false;
    if (device->sector_size != kSectorSize || device->read_only) return false;
    if (device->sector_count < kLogStart + 4) return false;
    if (device->read_sector == nullptr || device->write_sector == nullptr) return false;

    BlockDevice* saved_device = g_device;
    g_device = device;

    U8 sector[kSectorSize];
    memset(sector, 0, sizeof(sector));
    put32(sector + 0, kSuperMagic);
    put32(sector + 4, kVersion);
    put32(sector + 8, kSectorSize);
    put32(sector + 12, kLogStart);
    put32(sector + 16, static_cast<U32>(device->sector_count & 0xFFFFFFFFULL));
    put32(sector + 20, 0);

    bool ok = write_sector(0, sector);
    if (ok) { memset(sector, 0, sizeof(sector)); ok = write_sector(kLogStart, sector); }

    g_device = saved_device;
    return ok;
}

bool fs_mount(BlockDevice* device) {
    if (device == nullptr || !device->active || device->sector_size != kSectorSize)
        return false;
    if (device->read_sector == nullptr) return false;

    U8 sector[kSectorSize];
    if (!block_read(device, 0, sector)) return false;
    if (get32(sector + 0) != kSuperMagic) return false;
    if (get32(sector + 4) != kVersion) return false;
    if (get32(sector + 8) != kSectorSize) return false;
    if (get32(sector + 12) != kLogStart) return false;

    g_device = device;
    g_mounted = true;
    scan_log();
    return true;
}

void fs_unmount() {
    g_mounted = false;
    g_device = nullptr;
    reset_nodes();
    g_mounted = false;
    g_device = nullptr;
}

/* ------------------------------ filesystem --------------------------- */

bool fs_mkdir(const char* path) {
    if (path == nullptr || !validate_path_impl(path) || equals(path, "/")) return false;
    if (name_taken(path)) return false;
    if (!parent_exists_dir(path)) return false;
    return append_record(kRecordDir, path, nullptr, 0);
}

bool fs_write_file(const char* path, const void* data, U32 length) {
    if (path == nullptr || !validate_path_impl(path) || equals(path, "/")) return false;
    Node* existing = find_node(path);
    if (existing != nullptr && existing->is_dir) return false;
    if (!parent_exists_dir(path)) return false;
    return append_record(kRecordFile, path, data, length);
}

bool fs_create(const char* path) {
    if (path == nullptr || !validate_path_impl(path) || equals(path, "/")) return false;
    if (name_taken(path)) return false;
    return fs_write_file(path, "", 0);
}

bool fs_read_at(const char* path, U64 offset, void* buffer, U32 length,
                U32* read_out) {
    if (read_out != nullptr) *read_out = 0;
    if (!g_mounted || buffer == nullptr || path == nullptr) return false;
    Node* node = find_node(path);
    if (node == nullptr || node->is_dir) return false;

    U32 produced = 0;
    if (offset < node->size && length != 0) {
        const U32 available = node->size - static_cast<U32>(offset);
        const U32 want = length < available ? length : available;
        auto* out = static_cast<U8*>(buffer);
        U8 block[kSectorSize];
        while (produced < want) {
            const U64 absolute = offset + produced;
            const U64 block_index = absolute / kSectorSize;
            const U32 in_block = static_cast<U32>(absolute % kSectorSize);
            if (!read_sector(node->payload_lba + block_index, block)) return false;
            U32 chunk = kSectorSize - in_block;
            if (chunk > want - produced) chunk = want - produced;
            memcpy(out + produced, block + in_block, chunk);
            produced += chunk;
        }
    }
    if (read_out != nullptr) *read_out = produced;
    return true;
}

bool fs_read_file(const char* path, void* buffer, U32 length, U32* read_out) {
    return fs_read_at(path, 0, buffer, length, read_out);
}

bool fs_delete(const char* path) {
    if (path == nullptr || !validate_path_impl(path) || equals(path, "/")) return false;
    Node* node = find_node(path);
    if (node == nullptr) return false;
    if (node->is_dir && !dir_is_empty(path)) return false;
    return append_record(kRecordDelete, path, nullptr, 0);
}

bool fs_stat(const char* path, FsStat* out) {
    if (out == nullptr || path == nullptr || !validate_path_impl(path)) return false;
    if (equals(path, "/")) { out->exists = true; out->is_dir = true; out->size = 0; return true; }
    Node* node = find_node(path);
    if (node == nullptr) { out->exists = false; out->is_dir = false; out->size = 0; return true; }
    out->exists = true;
    out->is_dir = node->is_dir;
    out->size = node->size;
    return true;
}

U32 fs_list(const char* directory, FsDirEntry* entries, U32 max_entries) {
    if (directory == nullptr || entries == nullptr || max_entries == 0) return 0;
    if (!validate_path_impl(directory)) return 0;
    Node* dir = equals(directory, "/") ? root_node() : find_node(directory);
    if (dir == nullptr || !dir->is_dir) return 0;

    const bool root = equals(directory, "/");
    const U32 directory_len = string_length(directory);
    U32 produced = 0;
    for (U32 i = 1; i < kFsNodeMax && produced < max_entries; ++i) {
        if (!g_nodes[i].active) continue;
        const char* path = g_nodes[i].path;
        bool child = false;
        if (root) {
            child = true;
            for (U32 j = 1; path[j] != '\0'; ++j)
                if (path[j] == '/') { child = false; break; }
        } else if (has_prefix_component(path, directory)) {
            const char* rest = path + directory_len + 1;
            child = true;
            for (U32 j = 0; rest[j] != '\0'; ++j)
                if (rest[j] == '/') { child = false; break; }
        }
        if (!child) continue;
        copy_string(entries[produced].name, base_name(path), kFsNameMax);
        entries[produced].is_dir = g_nodes[i].is_dir;
        entries[produced].size = g_nodes[i].size;
        ++produced;
    }
    return produced;
}

U32 fs_log_end() { return static_cast<U32>(g_log_end); }
U32 fs_node_count() { return g_node_count; }

/* ------------------------------ VFS ---------------------------------- */

bool vfs_mount(BlockDevice* device) { return fs_mount(device); }
void vfs_unmount() { fs_unmount(); }
bool vfs_mkdir(const char* path) { return fs_mkdir(path); }
bool vfs_create(const char* path) { return fs_create(path); }
bool vfs_write(const char* path, const void* data, U32 length) { return fs_write_file(path, data, length); }
bool vfs_read(const char* path, void* buffer, U32 length, U32* read_out) { return fs_read_file(path, buffer, length, read_out); }
bool vfs_read_at(const char* path, U64 offset, void* buffer, U32 length, U32* read_out) { return fs_read_at(path, offset, buffer, length, read_out); }
bool vfs_delete(const char* path) { return fs_delete(path); }
bool vfs_stat(const char* path, FsStat* out) { return fs_stat(path, out); }
U32 vfs_list(const char* directory, FsDirEntry* entries, U32 max_entries) { return fs_list(directory, entries, max_entries); }
