#include "core/file_io.h"

#include "core/log.h"
#include "core/platform.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace spline {
namespace {

#if defined(_WIN32)
Error system_error(const fs::path& path, const char* action) {
    const DWORD code = GetLastError();
    Error e;
    e.where = path_to_utf8(path);
    e.code = code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND ? ErrorCode::not_found
             : code == ERROR_ACCESS_DENIED || code == ERROR_SHARING_VIOLATION ? ErrorCode::access_denied
                                                                                : ErrorCode::io;
    e.message = std::string("could not ") + action + " (" + std::system_category().message(static_cast<int>(code)) + ").";
    if (code == ERROR_SHARING_VIOLATION) e.hint = "Close the other program that has the file open, then try again.";
    if (code == ERROR_DISK_FULL) e.hint = "Free some disk space, then try again.";
    return e;
}
using Handle = HANDLE;
const Handle bad_handle = INVALID_HANDLE_VALUE;
void close_handle(Handle h) { CloseHandle(h); }
#else
Error system_error(const fs::path& path, const char* action) {
    const int code = errno;
    Error e;
    e.where = path_to_utf8(path);
    e.code = code == ENOENT ? ErrorCode::not_found
             : code == EACCES || code == EPERM || code == EROFS ? ErrorCode::access_denied
                                                                : ErrorCode::io;
    e.message = std::string("could not ") + action + " (" + std::system_category().message(code) + ").";
    if (code == ENOSPC) e.hint = "Free some disk space, then try again.";
    return e;
}
using Handle = int;
constexpr Handle bad_handle = -1;
void close_handle(Handle h) { ::close(h); }
#endif

struct Closer {
    Handle h;
    ~Closer() {
        if (h != bad_handle) close_handle(h);
    }
};

Status write_new_file(const fs::path& path, std::string_view contents, const fs::path& mode_from,
                      const std::function<bool(SaveStage)>& crash_test, bool& created, bool& crashed) {
#if defined(_WIN32)
    (void)mode_from;
    Closer file{CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)};
#else
    Closer file{::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666)};
#endif
    if (file.h == bad_handle) return system_error(path, "create a temporary file");
    created = true;
#if !defined(_WIN32)
    struct stat info {};
    if (::stat(mode_from.c_str(), &info) == 0 && ::fchmod(file.h, info.st_mode & 07777) != 0) {
        log::warning("save", "could not copy file permissions");
    }
#endif
    std::size_t done = 0;
    while (done < contents.size()) {
        const std::size_t chunk = std::min<std::size_t>(contents.size() - done, 1u << 26);
#if defined(_WIN32)
        DWORD written = 0;
        if (!WriteFile(file.h, contents.data() + done, static_cast<DWORD>(chunk), &written, nullptr) || written == 0) {
            return system_error(path, "write");
        }
#else
        const ssize_t written = ::write(file.h, contents.data() + done, chunk);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) return system_error(path, "write");
#endif
        done += static_cast<std::size_t>(written);
    }
    if (crash_test && !crash_test(SaveStage::temp_written)) {
        crashed = true;
        return {};
    }
#if defined(_WIN32)
    if (!FlushFileBuffers(file.h)) return system_error(path, "flush to disk");
#else
    if (::fsync(file.h) != 0) return system_error(path, "flush to disk");
#endif
    return {};
}

Status replace_file(const fs::path& from, const fs::path& to) {
#if defined(_WIN32)
    // Virus scanners and indexers can hold the file for a moment.
    for (int attempt = 0;; ++attempt) {
        if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return {};
        const DWORD code = GetLastError();
        if (attempt == 5 || (code != ERROR_ACCESS_DENIED && code != ERROR_SHARING_VIOLATION)) {
            SetLastError(code);
            return system_error(to, "replace the file");
        }
        Sleep(20u << attempt);
    }
#else
    if (::rename(from.c_str(), to.c_str()) != 0) return system_error(to, "replace the file");
    const int folder = ::open(to.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (folder >= 0) {
        ::fsync(folder);
        ::close(folder);
    }
    return {};
#endif
}

Status make_backup(const fs::path& path, int keep) {
    std::error_code ec;
    const fs::path newest = backup_path(path, 1);
    fs::create_directories(newest.parent_path(), ec);
    // Copy first. The older backups move only once the new copy is complete.
    fs::path fresh = newest;
    fresh += ".new";
    fs::copy_file(path, fresh, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        return Error{ErrorCode::io, "could not make a backup (" + ec.message() + "), so nothing was saved.",
                     path_to_utf8(fresh), "Check the free space and permissions of that folder."};
    }
    for (int i = keep; i > 1; --i) {
        fs::rename(backup_path(path, i - 1), backup_path(path, i), ec); // a missing one is fine
    }
    fs::rename(fresh, newest, ec);
    if (ec) {
        return Error{ErrorCode::io, "could not make a backup (" + ec.message() + "), so nothing was saved.",
                     path_to_utf8(newest), ""};
    }
    return {};
}

} // namespace

Result<std::shared_ptr<RandomAccessFile>> RandomAccessFile::open(const fs::path& path) {
    std::shared_ptr<RandomAccessFile> file(new RandomAccessFile);
    file->name_ = path_to_utf8(path);
#if defined(_WIN32)
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return system_error(path, "open");
    file->handle_ = reinterpret_cast<std::intptr_t>(h);
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size)) return system_error(path, "read the size");
    file->size_ = static_cast<std::uint64_t>(size.QuadPart);
#else
    const int h = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (h < 0) return system_error(path, "open");
    file->handle_ = h;
    struct stat info {};
    if (::fstat(h, &info) != 0) return system_error(path, "read the size");
    if (!S_ISREG(info.st_mode)) {
        return Error{ErrorCode::invalid_argument, "this is not a regular file.", path_to_utf8(path), ""};
    }
    file->size_ = static_cast<std::uint64_t>(info.st_size);
#endif
    return file;
}

RandomAccessFile::~RandomAccessFile() {
    if (handle_ == -1) return;
#if defined(_WIN32)
    CloseHandle(reinterpret_cast<HANDLE>(handle_));
#else
    ::close(static_cast<int>(handle_));
#endif
}

Status RandomAccessFile::read(std::uint64_t offset, std::span<unsigned char> out) const {
    if (offset > size_ || out.size() > size_ - offset) {
        return Error{ErrorCode::corrupt, "tried to read past the end of the file.", name_, ""};
    }
    std::size_t done = 0;
    while (done < out.size()) {
        const std::size_t chunk = std::min<std::size_t>(out.size() - done, 1u << 26);
        const std::uint64_t at = offset + done;
#if defined(_WIN32)
        OVERLAPPED position{};
        position.Offset = static_cast<DWORD>(at);
        position.OffsetHigh = static_cast<DWORD>(at >> 32);
        DWORD got = 0;
        if (!ReadFile(reinterpret_cast<HANDLE>(handle_), out.data() + done, static_cast<DWORD>(chunk), &got, &position)) {
            return system_error(path_from_utf8(name_), "read");
        }
#else
        const ssize_t got = ::pread(static_cast<int>(handle_), out.data() + done, chunk, static_cast<off_t>(at));
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) return system_error(path_from_utf8(name_), "read");
#endif
        if (got == 0) return Error{ErrorCode::io, "the file became shorter while it was read.", name_, "Try again."};
        done += static_cast<std::size_t>(got);
    }
    return {};
}

Result<std::string> read_file(const fs::path& path, std::uint64_t max_size) {
    auto file = RandomAccessFile::open(path);
    if (!file) return file.error();
    const std::uint64_t size = (*file)->size();
    if (size > max_size) {
        return Error{ErrorCode::too_large,
                     "the file has " + std::to_string(size) + " bytes, and the limit is " + std::to_string(max_size) + ".",
                     path_to_utf8(path), ""};
    }
    std::string out(static_cast<std::size_t>(size), '\0');
    if (auto s = (*file)->read(0, {reinterpret_cast<unsigned char*>(out.data()), out.size()}); !s) return s.error();
    return out;
}

Result<std::string> read_file_from(const fs::path& path, std::uint64_t from, std::uint64_t max_size) {
    auto file = RandomAccessFile::open(path);
    if (!file) return file.error();
    const std::uint64_t size = (*file)->size();
    if (size <= from) return std::string();
    std::string out(static_cast<std::size_t>(std::min(size - from, max_size)), '\0');
    if (auto s = (*file)->read(from, {reinterpret_cast<unsigned char*>(out.data()), out.size()}); !s) return s.error();
    return out;
}

FileStamp stamp_of(std::string_view contents) { return {true, contents.size(), hash64(contents)}; }

Result<FileStamp> stamp_file(const fs::path& path, std::uint64_t max_size) {
    auto contents = read_file(path, max_size);
    if (contents) return stamp_of(*contents);
    if (contents.error().code == ErrorCode::not_found) return FileStamp{};
    return contents.error();
}

fs::path backup_path(const fs::path& path, int number) {
    fs::path name = path.filename();
    name += "." + std::to_string(number);
    return path.parent_path() / ".spline-backup" / name;
}

Status save_file(const fs::path& requested, std::string_view contents, const SaveOptions& options) {
    std::error_code ec;
    // Follow links, so that a linked map is updated instead of being replaced.
    fs::path path = fs::weakly_canonical(requested, ec);
    if (ec || path.empty()) path = requested;
    if (fs::is_directory(path, ec)) {
        return Error{ErrorCode::invalid_argument, "this is a folder, not a file.", path_to_utf8(path), "Add a file name."};
    }
    static std::atomic<unsigned> counter{0};
    fs::path temp = path;
    temp += ".tmp" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count() % 1000000007) + "-" +
            std::to_string(counter++);

    bool created = false;
    bool crashed = false;
    const auto stop_here = [&](SaveStage stage) {
        crashed = crashed || (options.crash_test && !options.crash_test(stage));
        return crashed;
    };
    const Error crash{ErrorCode::cancelled, "stopped by a crash test.", path_to_utf8(path), ""};
    const auto fail = [&](Error e) -> Status {
        std::error_code ignored;
        fs::remove(temp, ignored);
        return e;
    };

    if (auto s = write_new_file(temp, contents, path, options.crash_test, created, crashed); !s) {
        // Never remove a file that this call did not create.
        return created ? fail(s.error()) : s;
    }
    if (crashed || stop_here(SaveStage::temp_flushed)) return crash;

    // Compare late, so that the gap between the check and the rename is small.
    if (options.expected) {
        auto now = stamp_file(path, UINT64_MAX);
        if (!now) return fail(now.error());
        if (*now != *options.expected) {
            return fail({ErrorCode::conflict,
                         now->exists ? "the file changed on disk after it was opened."
                                     : "the file was removed from disk after it was opened.",
                         path_to_utf8(path), "Reload it, save under another name, or confirm that you want to overwrite it."});
        }
    }
    if (options.backups > 0 && fs::exists(path, ec)) {
        if (auto s = make_backup(path, options.backups); !s) return fail(s.error());
    }
    if (stop_here(SaveStage::backup_made) || stop_here(SaveStage::before_replace)) return crash;
    if (auto s = replace_file(temp, path); !s) return fail(s.error());
    return {};
}

} // namespace spline
