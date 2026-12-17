// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace droidvm::pkg {

struct DiskFsEntry {
    std::string name;
    std::string path; // Windows-style backslash path, e.g. \Windows\System32\winload.efi
    bool is_dir = false;
    uint64_t size = 0;
};

struct DiskFsListing {
    std::string partition; // "windows" or "esp"
    std::string path;      // Normalized Windows-style path, e.g. "\" or "\Windows\System32"
    std::vector<DiskFsEntry> entries;
};

struct DiskPartitionInfo {
    uint32_t index = 0;      // 1-based partition number
    std::string name;        // GPT UTF-16LE name or MBR type label
    std::string type_guid;   // GPT Type GUID "{XXXXXXXX-...}" or MBR type "0x07"
    std::string type_name;   // Friendly type name (e.g. "EFI System Partition", "Basic Data")
    std::string unique_guid; // GPT Unique Partition GUID (empty for MBR)
    std::string filesystem;  // Detected filesystem: FAT32/FAT16/NTFS/exFAT/ReFS/ext4/ext3/ext2/Linux swap/Raw
    uint64_t start_bytes = 0;
    uint64_t size_bytes = 0;
    bool bootable = false;
};

struct DiskPartitionTable {
    std::string scheme;    // "gpt", "mbr", or "raw"
    std::string disk_guid; // GPT DiskGUID "{XXXXXXXX-...}" or MBR "0xXXXXXXXX"
    uint32_t sector_size = 512;
    uint64_t disk_size = 0;
    std::vector<DiskPartitionInfo> partitions;
};

// Read-only directory listing inside a standalone raw or QCOW2 v2/v3 Windows disk image.
// Supports GPT ESP (FAT32) and Windows NTFS partitions without external dependencies.
// Throws std::runtime_error on I/O, format, or path errors.
DiskFsListing list_windows_disk_directory(
    const std::string& image_path,
    const std::string& partition,
    const std::string& raw_dir_path);

// Read-only GPT / MBR partition table and filesystem probe for a raw or QCOW2 v2/v3 disk image.
// Throws std::runtime_error on I/O or format errors.
DiskPartitionTable list_disk_partitions(const std::string& image_path);

} // namespace droidvm::pkg
