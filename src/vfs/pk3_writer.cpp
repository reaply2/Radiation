#include "vfs/pk3_writer.h"

#include "vfs/pk3.h"

#include <libdeflate.h>
#include <memory>

namespace spline {
namespace {

void put16(std::string& out, std::uint32_t v) {
    out.push_back(static_cast<char>(v & 0xff));
    out.push_back(static_cast<char>(v >> 8 & 0xff));
}
void put32(std::string& out, std::uint32_t v) {
    put16(out, v & 0xffff);
    put16(out, v >> 16);
}

} // namespace

Status Pk3Writer::add(std::string_view name, std::string_view contents) {
    if (!is_safe_asset_name(name) || name.size() > 0xffff) {
        return Error{ErrorCode::invalid_argument, "the game cannot use this file name.", std::string(name),
                     "Use a relative path without \"..\" or \":\"."};
    }
    if (count_ == 0xfffe || contents.size() > 0x7fffffff || data_.size() + contents.size() > 0xf0000000) {
        return Error{ErrorCode::too_large, "the pk3 would be too large for the game to read.", std::string(name), ""};
    }
    struct Free {
        void operator()(libdeflate_compressor* c) const { libdeflate_free_compressor(c); }
    };
    const std::unique_ptr<libdeflate_compressor, Free> compressor(libdeflate_alloc_compressor(6));
    if (!compressor) return Error{ErrorCode::internal, "out of memory.", std::string(name), ""};
    std::string packed(contents.size(), '\0');
    // Returns 0 when the result does not fit, which means storing is smaller.
    const std::size_t size =
        libdeflate_deflate_compress(compressor.get(), contents.data(), contents.size(), packed.data(), packed.size());
    const bool stored = size == 0 || size >= contents.size();
    if (stored) packed.assign(contents);
    else packed.resize(size);

    const auto offset = static_cast<std::uint32_t>(data_.size());
    std::string common; // the fields both headers share
    put16(common, 20);
    put16(common, 0);
    put16(common, stored ? 0 : 8);
    put16(common, 0);
    put16(common, 0x21); // 1 January 1980, so that equal input gives equal output
    put32(common, libdeflate_crc32(0, contents.data(), contents.size()));
    put32(common, static_cast<std::uint32_t>(packed.size()));
    put32(common, static_cast<std::uint32_t>(contents.size()));
    put16(common, static_cast<std::uint32_t>(name.size()));
    put16(common, 0);

    put32(data_, 0x04034b50);
    data_.append(common).append(name).append(packed);
    put32(directory_, 0x02014b50);
    put16(directory_, 20);
    directory_.append(common);
    put16(directory_, 0);
    put16(directory_, 0);
    put16(directory_, 0);
    put32(directory_, 0);
    put32(directory_, offset);
    directory_.append(name);
    ++count_;
    return {};
}

std::string Pk3Writer::finish() {
    std::string out = std::move(data_);
    const auto offset = static_cast<std::uint32_t>(out.size());
    out.append(directory_);
    put32(out, 0x06054b50);
    put32(out, 0);
    put16(out, count_);
    put16(out, count_);
    put32(out, static_cast<std::uint32_t>(directory_.size()));
    put32(out, offset);
    put16(out, 0);
    *this = {};
    return out;
}

} // namespace spline
