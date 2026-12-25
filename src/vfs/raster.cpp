#include "vfs/raster.h"

#include <libdeflate.h>

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <string>

namespace spline {
namespace {

constexpr const char* how = "In QGIS, right-click the layer, choose Export > Save As, GeoTIFF with raw data, and EPSG:4326.";
Error bad(std::string what) { return Error{ErrorCode::corrupt, std::move(what), "", how}; }
Error cannot(std::string what) { return Error{ErrorCode::unsupported, std::move(what), "", how}; }

// Reads numbers in the byte order of the file. Outside of the data everything is 0.
struct Bytes {
    std::string_view data;
    bool big = false;
    std::uint64_t get(std::size_t at, unsigned size) const {
        if (at > data.size() || data.size() - at < size) return 0;
        std::uint64_t v = 0;
        for (unsigned i = 0; i < size; ++i) v |= static_cast<std::uint64_t>(static_cast<std::uint8_t>(data[at + (big ? size - 1 - i : i)])) << (8 * i);
        return v;
    }
    bool has(std::size_t at, std::uint64_t size) const { return at <= data.size() && size <= data.size() - at; }
};

struct Field { unsigned type = 0; std::size_t count = 0, at = 0; };
unsigned size_of(unsigned type) {
    switch (type) {
    case 1: case 2: case 6: case 7: return 1;
    case 3: case 8: return 2;
    case 4: case 9: case 11: return 4;
    case 5: case 10: case 12: return 8;
    default: return 0;
    }
}

struct Tiff {
    Bytes in;
    std::map<unsigned, Field> fields;
    double number(unsigned tag, std::size_t i, double other) const {
        const auto it = fields.find(tag);
        if (it == fields.end() || i >= it->second.count) return other;
        const Field& f = it->second;
        const std::uint64_t v = in.get(f.at + i * size_of(f.type), size_of(f.type));
        if (f.type == 11) return static_cast<double>(std::bit_cast<float>(static_cast<std::uint32_t>(v)));
        if (f.type == 12) return std::bit_cast<double>(v);
        return static_cast<double>(v);
    }
    std::size_t whole(unsigned tag, std::size_t i, std::size_t other) const {
        const double v = number(tag, i, static_cast<double>(other));
        return v >= 0 && v < 9e15 ? static_cast<std::size_t>(v) : 0;
    }
    std::size_t count(unsigned tag) const { const auto it = fields.find(tag); return it == fields.end() ? 0 : it->second.count; }
};

// The kind of LZW that TIFF uses: codes grow one step early, the high bit comes first.
bool unpack_lzw(std::string_view in, std::string& out, std::size_t size) {
    struct Entry { std::uint16_t before; std::uint8_t last, first; std::uint16_t length; };
    std::vector<Entry> table(4097);
    for (unsigned i = 0; i < 256; ++i) table[i] = {0, static_cast<std::uint8_t>(i), static_cast<std::uint8_t>(i), 1};
    unsigned next = 258, width = 9, old = 4096;
    std::uint32_t bits = 0;
    unsigned have = 0;
    for (std::size_t at = 0; out.size() < size;) {
        while (have < width) {
            if (at >= in.size()) return true; // too short. The rest stays empty
            bits = (bits << 8) | static_cast<std::uint8_t>(in[at++]), have += 8;
        }
        const unsigned code = (bits >> (have - width)) & ((1u << width) - 1);
        have -= width;
        if (code == 257) return true;
        if (code == 256) { next = 258, width = 9, old = 4096; continue; }
        const bool known = code < 256 || (code >= 258 && code < next);
        if (!known && (old == 4096 || code != next)) return false;
        if (old != 4096 && next < 4096) {
            table[next] = {static_cast<std::uint16_t>(old), known ? table[code].first : table[old].first, table[old].first, static_cast<std::uint16_t>(table[old].length + 1)};
            ++next;
        } else if (!known) return false;
        const std::size_t begin = out.size(), length = table[code].length;
        out.resize(begin + length);
        for (std::size_t i = length, c = code; i-- > 0; c = table[c].before) out[begin + i] = static_cast<char>(table[c].last);
        if (next + 1 >= (1u << width) && width < 12) ++width;
        old = code;
    }
    return true;
}
bool unpack_bits(std::string_view in, std::string& out, std::size_t size) {
    for (std::size_t at = 0; at < in.size() && out.size() < size;) {
        const int n = static_cast<signed char>(in[at++]);
        if (n >= 0) {
            const std::size_t count = static_cast<std::size_t>(n) + 1;
            if (in.size() - at < count) return false;
            out.append(in.substr(at, count)), at += count;
        } else if (n != -128) {
            if (at >= in.size()) return false;
            out.append(static_cast<std::size_t>(1 - n), in[at++]);
        }
    }
    return true;
}

} // namespace

Result<Raster> read_geotiff(std::string_view data) {
    Tiff t;
    t.in.data = data;
    if (data.size() < 8 || (data.substr(0, 2) != "II" && data.substr(0, 2) != "MM")) return bad("this is not a TIFF picture.");
    t.in.big = data[0] == 'M';
    if (t.in.get(2, 2) == 43) return cannot("this is a BigTIFF, which is made for files over 4 GB.");
    if (t.in.get(2, 2) != 42) return bad("this is not a TIFF picture.");
    const std::size_t list = t.in.get(4, 4), entries = t.in.get(list, 2);
    if (!entries || !t.in.has(list, 2 + entries * 12)) return bad("the TIFF picture is damaged at its beginning.");
    for (std::size_t i = 0; i < entries; ++i) {
        const std::size_t at = list + 2 + i * 12;
        Field f{static_cast<unsigned>(t.in.get(at + 2, 2)), static_cast<std::size_t>(t.in.get(at + 4, 4)), at + 8};
        const std::uint64_t bytes = static_cast<std::uint64_t>(f.count) * size_of(f.type);
        if (!bytes) continue;
        if (bytes > 4) f.at = t.in.get(at + 8, 4);
        if (!t.in.has(f.at, bytes)) return bad("the TIFF picture is damaged: a list lies outside of the file.");
        t.fields[static_cast<unsigned>(t.in.get(at, 2))] = f;
    }

    Raster out;
    const std::size_t width = t.whole(256, 0, 0), height = t.whole(257, 0, 0), samples = t.whole(277, 0, 1), depth = t.whole(258, 0, 1);
    const std::size_t format = t.whole(339, 0, 1), packing = t.whole(259, 0, 1), predictor = t.whole(317, 0, 1);
    if (!width || !height || width > 100000 || height > 100000 || width * height > max_raster_values) return Error{ErrorCode::too_large, "the picture has " + std::to_string(width) + " x " + std::to_string(height) + " values. At most 64 million are possible.", "", "Save only the area of your map in QGIS."};
    if (samples != 1) return cannot("the picture has " + std::to_string(samples) + " colors, so it is not a picture of heights.");
    if (!((format == 3 && (depth == 32 || depth == 64)) || ((format == 1 || format == 2) && (depth == 8 || depth == 16 || depth == 32)))) return cannot("the numbers in it have an unusual size.");
    const bool tiled = t.fields.contains(322);
    const std::size_t part_w = tiled ? t.whole(322, 0, 0) : width, part_h = tiled ? t.whole(323, 0, 0) : std::min(height, t.whole(278, 0, height));
    const unsigned at_tag = tiled ? 324 : 273, size_tag = tiled ? 325 : 279;
    if (!part_w || !part_h || part_w > 65536 * 2 || part_h > 100000 || part_w * part_h > max_raster_values) return bad("the TIFF picture is damaged: its parts have no size.");
    const std::size_t across = (width + part_w - 1) / part_w, down = (height + part_h - 1) / part_h, bytes = depth / 8;
    if (t.count(at_tag) < across * down || t.count(size_tag) < across * down) return bad("the TIFF picture is damaged: parts are missing.");
    if (packing != 1 && packing != 5 && packing != 8 && packing != 32946 && packing != 32773) return cannot("the picture is packed in a way that the editor cannot read.");

    float none = std::numeric_limits<float>::quiet_NaN();
    if (const auto it = t.fields.find(42113); it != t.fields.end()) { // GDAL_NODATA, a text
        const std::string text(data.substr(it->second.at, std::min<std::size_t>(it->second.count, 40)));
        double v = 0;
        if (std::from_chars(text.data() + std::min(text.find_first_not_of(' '), text.size()), text.data() + text.size(), v).ec == std::errc()) none = static_cast<float>(v);
    }
    out.width = static_cast<int>(width), out.height = static_cast<int>(height);
    out.values.assign(width * height, std::numeric_limits<float>::quiet_NaN());
    struct Free { void operator()(libdeflate_decompressor* d) const { libdeflate_free_decompressor(d); } };
    const std::unique_ptr<libdeflate_decompressor, Free> inflater(libdeflate_alloc_decompressor());
    std::string plain;
    for (std::size_t part = 0; part < across * down; ++part) {
        const std::size_t at = t.whole(at_tag, part, 0), size = t.whole(size_tag, part, 0), top = part / across * part_h, left = part % across * part_w;
        if (!size) continue; // GDAL leaves out empty parts
        if (!t.in.has(at, size)) return bad("the TIFF picture is damaged: a part lies outside of the file.");
        const std::string_view packed = data.substr(at, size);
        const std::size_t rows = tiled ? part_h : std::min(part_h, height - top), wanted = part_w * rows * bytes;
        plain.clear();
        if (packing == 1) plain = packed.substr(0, wanted);
        else if (packing == 5) { if (!unpack_lzw(packed, plain, wanted)) return bad("the TIFF picture is damaged: a part cannot be unpacked."); }
        else if (packing == 32773) { if (!unpack_bits(packed, plain, wanted)) return bad("the TIFF picture is damaged: a part cannot be unpacked."); }
        else {
            plain.resize(wanted);
            std::size_t got = 0;
            if (!inflater || libdeflate_zlib_decompress(inflater.get(), packed.data(), packed.size(), plain.data(), plain.size(), &got) != LIBDEFLATE_SUCCESS) return bad("the TIFF picture is damaged: a part cannot be unpacked.");
            plain.resize(got);
        }
        plain.resize(wanted);
        const std::size_t line = part_w * bytes;
        if (predictor == 3) { // the bytes of a row are sorted by their weight, the highest first
            std::string sorted(line, '\0');
            for (std::size_t y = 0; y < rows; ++y) {
                char* row = plain.data() + y * line;
                for (std::size_t i = 1; i < line; ++i) row[i] = static_cast<char>(row[i] + row[i - 1]);
                for (std::size_t x = 0; x < part_w; ++x) for (std::size_t b = 0; b < bytes; ++b) sorted[x * bytes + (t.in.big ? b : bytes - 1 - b)] = row[b * part_w + x];
                std::memcpy(row, sorted.data(), line);
            }
        }
        const Bytes in{plain, t.in.big};
        for (std::size_t y = 0; y < rows && top + y < height; ++y) {
            std::uint64_t sum = 0;
            for (std::size_t x = 0; x < part_w; ++x) {
                std::uint64_t v = in.get(y * line + x * bytes, static_cast<unsigned>(bytes));
                if (predictor == 2) v = sum = sum + v;
                if (left + x >= width) continue;
                double value = 0;
                if (format == 3) value = bytes == 4 ? static_cast<double>(std::bit_cast<float>(static_cast<std::uint32_t>(v))) : std::bit_cast<double>(v);
                else if (format == 2) value = bytes == 1 ? static_cast<std::int8_t>(v) : bytes == 2 ? static_cast<std::int16_t>(v) : static_cast<std::int32_t>(v);
                else value = bytes == 1 ? static_cast<std::uint8_t>(v) : bytes == 2 ? static_cast<std::uint16_t>(v) : static_cast<std::uint32_t>(v);
                const auto f = static_cast<float>(value);
                // Nothing on Earth is higher or deeper. Some files use such numbers for unknown places.
                out.values[(top + y) * width + left + x] = f == none || !(std::abs(f) < 12000) ? std::numeric_limits<float>::quiet_NaN() : f;
            }
        }
    }

    // ---- Where it is. See the standard OGC 19-008r4 for these tags.
    out.step_x = t.number(33550, 0, 0), out.step_y = t.number(33550, 1, 0);
    if (!(out.step_x > 0) || !(out.step_y > 0) || t.count(33922) < 6) return cannot("the picture does not say where it is, or it is turned.");
    out.left = t.number(33922, 3, 0) - t.number(33922, 0, 0) * out.step_x, out.top = t.number(33922, 4, 0) + t.number(33922, 1, 0) * out.step_y;
    const std::size_t keys = t.whole(34735, 3, 0);
    int kind = 0;
    bool points = false;
    for (std::size_t i = 1; i <= keys && i < 1000; ++i) {
        const std::size_t key = t.whole(34735, i * 4, 0), place = t.whole(34735, i * 4 + 1, 0), v = t.whole(34735, i * 4 + 3, 0);
        if (place) continue; // a number of another list
        if (key == 1024) kind = static_cast<int>(v);
        if (key == 1025) points = v == 2;
        if ((key == 2048 && !out.epsg) || key == 3072) out.epsg = static_cast<int>(v);
    }
    if (out.epsg == 32767) out.epsg = 0; // defined by the user
    if (!out.epsg && kind == 2) out.epsg = 4326;
    if (points) out.left -= out.step_x / 2, out.top += out.step_y / 2; // the place is the middle of the first value
    if (!std::isfinite(out.left + out.top + out.step_x + out.step_y)) return bad("the place of the picture is not a number.");
    return out;
}

Result<Raster> read_ascii_grid(std::string_view data) {
    std::size_t at = 0;
    const auto word = [&]() -> std::string_view {
        while (at < data.size() && static_cast<unsigned char>(data[at]) <= ' ') ++at;
        const std::size_t begin = at;
        while (at < data.size() && static_cast<unsigned char>(data[at]) > ' ') ++at;
        return data.substr(begin, at - begin);
    };
    const auto number = [](std::string_view text, double& v) {
        if (text.starts_with('+')) text.remove_prefix(1);
        return std::from_chars(text.data(), text.data() + text.size(), v).ec == std::errc() && std::isfinite(v);
    };
    std::map<std::string, double> head;
    for (std::size_t before = at; head.size() < 8; before = at) {
        std::string name(word());
        for (char& c : name) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        if (name.empty() || name[0] < 'a' || name[0] > 'z') { at = before; break; }
        double v = 0;
        if (!number(word(), v)) return bad("the beginning of the grid is not understood.");
        head[name] = v;
    }
    const double w = head["ncols"], h = head["nrows"], step = head["cellsize"];
    if (!(w >= 1) || !(h >= 1) || w > 100000 || h > 100000 || !(step > 0)) return bad("this is neither a GeoTIFF nor an ASCII grid with heights.");
    if (w * h > static_cast<double>(max_raster_values)) return Error{ErrorCode::too_large, "the grid has more than 64 million values.", "", "Save only the area of your map in QGIS."};
    if (w * h > static_cast<double>(data.size())) return bad("the grid ends too early.");
    Raster out;
    out.width = static_cast<int>(w), out.height = static_cast<int>(h), out.step_x = out.step_y = step;
    out.left = head.contains("xllcenter") ? head["xllcenter"] - step / 2 : head["xllcorner"];
    out.top = (head.contains("yllcenter") ? head["yllcenter"] - step / 2 : head["yllcorner"]) + out.height * step;
    const double none = head.contains("nodata_value") ? head["nodata_value"] : -9999;
    out.values.resize(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height));
    for (float& f : out.values) {
        double v = 0;
        if (!number(word(), v)) return bad("the grid ends too early.");
        f = v == none || std::abs(v) >= 12000 ? std::numeric_limits<float>::quiet_NaN() : static_cast<float>(v);
    }
    return out;
}

Result<Raster> read_raster(std::string_view data) {
    return data.starts_with("II") || data.starts_with("MM") ? read_geotiff(data) : read_ascii_grid(data);
}

} // namespace spline
