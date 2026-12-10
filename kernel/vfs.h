#pragma once

#include "bootinfo.h"

// FalconFS v1 append-only log filesystem + VFS.  See docs/FILESYSTEM.md.

constexpr U32 kFsNameMax = 480;
constexpr U32 kFsComponentMax = 63;
constexpr U32 kFsNodeMax = 128;
constexpr U32 kFsSectorSize = 512;

struct FsDirEntry {
    char name[kFsNameMax];
    bool is_dir;
    U32 size;
};

struct FsStat {
    bool exists;
    bool is_dir;
    U32 size;
};

// Returns true if `path` is a valid normalized absolute FalconFS path.
bool fs_validate_path(const char* path);

bool falconfs_format(struct BlockDevice* device, bool confirm_erase);

bool fs_mount(struct BlockDevice* device);
void fs_unmount();

bool fs_mkdir(const char* path);
bool fs_create(const char* path);                    // empty file
bool fs_write_file(const char* path, const void* data, U32 length);
bool fs_read_file(const char* path, void* buffer, U32 length, U32* read_out);
bool fs_read_at(const char* path, U64 offset, void* buffer, U32 length,
                U32* read_out);
bool fs_delete(const char* path);                    // file or empty dir
bool fs_stat(const char* path, FsStat* out);
U32 fs_list(const char* directory, FsDirEntry* entries, U32 max_entries);
U32 fs_log_end();
U32 fs_node_count();

/* ------------------------------ VFS ---------------------------------- */

bool vfs_mount(struct BlockDevice* device);
void vfs_unmount();
bool vfs_mkdir(const char* path);
bool vfs_create(const char* path);
bool vfs_write(const char* path, const void* data, U32 length);
bool vfs_read(const char* path, void* buffer, U32 length, U32* read_out);
bool vfs_read_at(const char* path, U64 offset, void* buffer, U32 length,
                 U32* read_out);
bool vfs_delete(const char* path);
bool vfs_stat(const char* path, FsStat* out);
U32 vfs_list(const char* directory, FsDirEntry* entries, U32 max_entries);