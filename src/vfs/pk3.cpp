#include "vfs/pk3.h"

#include "core/platform.h"
#include "core/profile.h"

#include <algorithm>
#include <libdeflate.h>

namespace spline {
namespace {

constexpr std::uint32_t local_signature = 0x04034b50;
constexpr std::uint32_t central_signature = 0x02014b50;
constexpr std::uint32_t end_signature = 0x06054b50;
constexpr std::size_t local_size = 30, central_size = 46, end_size = 22;

std::uint16_t u16(const unsigned char* p) { return static_cast<std::uint16_t>(p[0] | p[1] << 8); }
std::uint32_t u32(const unsigned char* p) {
    return p[0] | static_cast<std::uint32_t>(p[1]) << 8 | static_cast<std::uint32_t>(p[2]) << 16 |
           static_cast<std::uint32_t>(p[3]) << 24;
}

} // namespace

bool is_safe_asset_name(std::string_view name) {
    return !name.empty() && name.front() != '/' && name.front() != '\\' && name.find(':') == std::string_view::npos &&
           name.find("..") == std::string_view::npos && name.find('\0') == std::string_view::npos;
}

Result<std::shared_ptr<const Pk3>> Pk3::open(const std::filesystem::path& path, const Pk3Limits& limits) {
    SPLINE_ZONE("Pk3::open");
    const std::string where = path_to_utf8(path);
    const auto corrupt = [&](std::string message) {
        return Error{ErrorCode::corrupt, "this pk3 is damaged: " + std::move(message), where,
                     "Download or copy the file again. The editor ignores it until then."};
    };
    auto file = RandomAccessFile::open(path);
    if (!file) return file.error();
    const std::uint64_t file_size = (*file)->size();
    if (file_size < end_size) return corrupt("it is too short to be an archive.");

    // The end record sits before an optional comment of up to 65,535 bytes.
    std::vector<unsigned char> tail(static_cast<std::size_t>(std::min<std::uint64_t>(file_size, end_size + 65535)));
    if (auto s = (*file)->read(file_size - tail.size(), tail); !s) return s.error();
    std::size_t at = tail.size() - end_size + 1;
    bool found = false;
    while (at > 0 && !found) {
        --at;
        found = u32(&tail[at]) == end_signature && at + end_size + u16(&tail[at + 20]) <= tail.size();
    }
    if (!found) return corrupt("the end record is missing.");
    const unsigned char* end = &tail[at];
    const std::uint32_t count = u16(end + 10);
    const std::uint64_t directory_size = u32(end + 12);
    const std::uint64_t directory_offset = u32(end + 16);
    if (count == 0xffff || directory_size == 0xffffffff || directory_offset == 0xffffffff) {
        return Error{ErrorCode::unsupported, "this pk3 uses the zip64 format, which the game cannot read.", where,
                     "Pack it again with fewer than 65,535 files and under 4 GB."};
    }
    if (u16(end + 4) != 0 || u16(end + 6) != 0 || u16(end + 8) != count) return corrupt("it is split over several disks.");
    if (count > limits.max_entries) return corrupt("it lists too many files.");
    const std::uint64_t end_offset = file_size - tail.size() + at;
    if (directory_size > end_offset || directory_offset > end_offset - directory_size) {
        return corrupt("the file list is outside the archive.");
    }

    std::shared_ptr<Pk3> pk3(new Pk3);
    pk3->path_ = path;
    pk3->file_ = *file;
    pk3->limits_ = limits;
    pk3->directory_ = end_offset - directory_size;
    pk3->base_ = pk3->directory_ - directory_offset;

    std::vector<unsigned char> directory(static_cast<std::size_t>(directory_size));
    if (auto s = (*file)->read(pk3->directory_, directory); !s) return s.error();
    pk3->entries_.reserve(std::min<std::size_t>(count, directory.size() / central_size));
    std::size_t pos = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (directory.size() - pos < central_size || u32(&directory[pos]) != central_signature) {
            return corrupt("the file list ends early.");
        }
        const unsigned char* p = &directory[pos];
        const std::size_t name_size = u16(p + 28);
        const std::size_t record = central_size + name_size + u16(p + 30) + u16(p + 32);
        if (directory.size() - pos < record) return corrupt("the file list ends early.");
        Pk3Entry entry;
        entry.name.assign(reinterpret_cast<const char*>(p + central_size), name_size);
        std::replace(entry.name.begin(), entry.name.end(), '\\', '/');
        entry.method = u16(p + 10);
        entry.crc = u32(p + 16);
        entry.compressed_size = u32(p + 20);
        entry.size = u32(p + 24);
        entry.header_offset = u32(p + 42);
        const bool encrypted = (u16(p + 8) & 1) != 0;
        pos += record;
        if (!entry.name.empty() && entry.name.back() == '/') continue; // folder

        std::string problem;
        if (!is_safe_asset_name(entry.name)) problem = "has a name the game refuses";
        else if (encrypted) problem = "is encrypted";
        else if (entry.method != 0 && entry.method != 8) problem = "uses an unknown compression method";
        else if (entry.size > limits.max_file_size) problem = "is too large";
        else if (entry.header_offset + local_size > directory_offset) problem = "points outside the archive";
        if (!problem.empty()) {
            if (pk3->warnings_.size() < 100) pk3->warnings_.push_back("\"" + entry.name + "\" " + problem + ".");
            continue;
        }
        pk3->entries_.push_back(std::move(entry));
    }
    return std::shared_ptr<const Pk3>(std::move(pk3));
}

Result<std::string> Pk3::read(const Pk3Entry& entry) const {
    SPLINE_ZONE("Pk3::read");
    const auto corrupt = [&](const char* message) {
        return Error{ErrorCode::corrupt, message, path_to_utf8(path_) + "/" + entry.name,
                     "Download or copy the pk3 again."};
    };
    if (entry.size > limits_.max_file_size) return corrupt("the file is too large.");
    unsigned char header[local_size];
    const std::uint64_t start = base_ + entry.header_offset;
    if (auto s = file_->read(start, header); !s) return s.error();
    if (u32(header) != local_signature) return corrupt("the file header is damaged.");
    const std::uint64_t data = start + local_size + u16(header + 26) + u16(header + 28);
    if (data > directory_ || entry.compressed_size > directory_ - data) return corrupt("the data is outside the archive.");
    if (entry.method == 0 && entry.compressed_size != entry.size) return corrupt("the sizes do not match.");
    // Deflate cannot shrink data by more than about 1032 to 1, so a larger claim
    // is false. Checking it here avoids a huge allocation for a tiny file.
    if (entry.method == 8 && entry.size / 1040 > entry.compressed_size) return corrupt("the sizes do not match.");

    std::string packed(entry.compressed_size, '\0');
    if (auto s = file_->read(data, {reinterpret_cast<unsigned char*>(packed.data()), packed.size()}); !s) return s.error();
    std::string out;
    if (entry.method == 0) {
        out = std::move(packed);
    } else {
        struct Free {
            void operator()(libdeflate_decompressor* d) const { libdeflate_free_decompressor(d); }
        };
        thread_local const std::unique_ptr<libdeflate_decompressor, Free> inflater(libdeflate_alloc_decompressor());
        if (!inflater) return Error{ErrorCode::internal, "out of memory.", entry.name, ""};
        out.resize(entry.size);
        if (libdeflate_deflate_decompress(inflater.get(), packed.data(), packed.size(), out.data(), out.size(), nullptr) !=
            LIBDEFLATE_SUCCESS) {
            return corrupt("the compressed data is damaged.");
        }
    }
    if (libdeflate_crc32(0, out.data(), out.size()) != entry.crc) return corrupt("the checksum does not match.");
    return out;
}

} // namespace spline
