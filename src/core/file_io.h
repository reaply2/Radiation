#pragma once
// File access for user data. Saves never leave a half-written file behind.
#include "core/result.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace spline {

// Identifies a version of a file on disk, to notice outside changes.
struct FileStamp {
    bool exists = false;
    std::uint64_t size = 0;
    std::uint64_t hash = 0;
    friend bool operator==(const FileStamp&, const FileStamp&) = default;
};

Result<std::string> read_file(const std::filesystem::path& path, std::uint64_t max_size);
// What was added to a growing file since `from`, at most `max_size` of it.
Result<std::string> read_file_from(const std::filesystem::path& path, std::uint64_t from, std::uint64_t max_size);
FileStamp stamp_of(std::string_view contents);
// Reads the file, so the answer does not depend on file times.
Result<FileStamp> stamp_file(const std::filesystem::path& path, std::uint64_t max_size);

// Read-only access to parts of a large file from any thread.
class RandomAccessFile {
public:
    static Result<std::shared_ptr<RandomAccessFile>> open(const std::filesystem::path& path);
    ~RandomAccessFile();
    RandomAccessFile(const RandomAccessFile&) = delete;
    RandomAccessFile& operator=(const RandomAccessFile&) = delete;

    std::uint64_t size() const { return size_; }
    Status read(std::uint64_t offset, std::span<unsigned char> out) const;

private:
    RandomAccessFile() = default;
    std::intptr_t handle_ = -1;
    std::uint64_t size_ = 0;
    std::string name_;
};

enum class SaveStage { temp_written, temp_flushed, backup_made, before_replace };

struct SaveOptions {
    int backups = 5; // number of older versions to keep, 0 for none
    // When set, the save fails with ErrorCode::conflict unless the file on disk
    // still matches.
    const FileStamp* expected = nullptr;
    // Tests return false to stop at a stage, as a crash would: no cleanup runs.
    std::function<bool(SaveStage)> crash_test{};
};

// Writes a temporary file in the same folder, flushes it to disk, copies the
// current file to the backup folder, then renames the new file over the old one.
Status save_file(const std::filesystem::path& path, std::string_view contents, const SaveOptions& options = {});

// ".spline-backup/<name>.<n>" beside the file. 1 is the newest.
std::filesystem::path backup_path(const std::filesystem::path& path, int number);

} // namespace spline
