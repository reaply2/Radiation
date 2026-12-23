#pragma once
// Reads pk3 files (zip archives). Every field in the file is treated as
// hostile, so sizes and offsets are checked before use.
#include "core/file_io.h"
#include "core/result.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace spline {

struct Pk3Entry {
    std::string name; // as stored, with forward slashes
    std::uint64_t header_offset = 0;
    std::uint32_t compressed_size = 0;
    std::uint32_t size = 0;
    std::uint32_t crc = 0;
    std::uint16_t method = 0; // 0 stored, 8 deflate
};

struct Pk3Limits {
    std::uint32_t max_entries = 65535; // the format has no room for more without zip64
    std::uint32_t max_file_size = 256u << 20;
};

class Pk3 {
public:
    static Result<std::shared_ptr<const Pk3>> open(const std::filesystem::path& path, const Pk3Limits& limits = {});

    const std::filesystem::path& path() const { return path_; }
    const std::vector<Pk3Entry>& entries() const { return entries_; }
    // Entries that were left out, and why.
    const std::vector<std::string>& warnings() const { return warnings_; }
    // Safe to call from several threads at once. Checks the CRC.
    Result<std::string> read(const Pk3Entry& entry) const;

private:
    Pk3() = default;
    std::filesystem::path path_;
    std::shared_ptr<RandomAccessFile> file_;
    std::uint64_t base_ = 0; // bytes before the archive starts
    std::uint64_t directory_ = 0;
    Pk3Limits limits_;
    std::vector<Pk3Entry> entries_;
    std::vector<std::string> warnings_;
};

// False for names the game refuses (FS_FOpenFileReadDir in files.c rejects
// ".." and "::") and for absolute paths.
bool is_safe_asset_name(std::string_view name);

} // namespace spline
