#include "vfs/image.h"

#include "core/profile.h"

#include <algorithm>
#include <cstring>
#include <memory>

#if defined(_MSC_VER)
#pragma warning(push, 0)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 8192
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace spline {
namespace {

Error bad_image(std::string message) { return {ErrorCode::corrupt, std::move(message), "", "Export the image again as TGA, JPG or PNG."}; }

// The types LoadTGA accepts in the original (tr_image.c): 2, 3 and 10, and
// also colour maps and packed grey, which some tools write.
Result<Image> decode_tga(std::string_view data) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(data.data());
    if (data.size() < 18) return bad_image("the image file is too short.");
    const int id_length = bytes[0], map_type = bytes[1], type = bytes[2];
    const int map_first = bytes[3] | bytes[4] << 8, map_length = bytes[5] | bytes[6] << 8, map_bits = bytes[7];
    const int width = bytes[12] | bytes[13] << 8, height = bytes[14] | bytes[15] << 8, bits = bytes[16], attributes = bytes[17];
    const bool packed = type >= 9;
    const int base = packed ? type - 8 : type;
    if (map_type > 1 || (base != 1 && base != 2 && base != 3) || type > 11) return bad_image("this is not a TGA, JPG or PNG image.");
    if (width < 1 || height < 1 || width > max_image_side || height > max_image_side) return bad_image("the image has an impossible size.");
    const bool good_bits = base == 2 ? bits == 15 || bits == 16 || bits == 24 || bits == 32 : bits == 8;
    if (!good_bits || (base == 1 && (map_type != 1 || (map_bits != 24 && map_bits != 32)))) return bad_image("this kind of TGA image is not supported.");

    std::size_t at = 18 + static_cast<std::size_t>(id_length);
    const std::size_t map_start = at, map_step = static_cast<std::size_t>(map_bits) / 8;
    if (map_type == 1) at += static_cast<std::size_t>(map_length) * ((static_cast<std::size_t>(map_bits) + 7) / 8);
    if (at > data.size()) return bad_image("the image file is too short.");

    const std::size_t step = static_cast<std::size_t>(bits + 7) / 8;
    const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    // Packed runs hold at most 128 pixels, so a tiny file cannot ask for a huge image.
    if (packed ? (data.size() - at) / (step + 1) * 128 + 128 < count : (data.size() - at) / step < count) return bad_image("the image file is too short.");

    Image image;
    image.width = width;
    image.height = height;
    image.rgba.resize(count * 4);
    const auto pixel = [&](std::size_t from, std::uint8_t* out) {
        const unsigned char* p = bytes + from;
        out[3] = 255;
        if (base == 1) {
            const int index = p[0] - map_first;
            if (index < 0 || index >= map_length) {
                out[0] = out[1] = out[2] = 0;
                return;
            }
            const unsigned char* c = bytes + map_start + static_cast<std::size_t>(index) * map_step;
            out[0] = c[2], out[1] = c[1], out[2] = c[0];
            if (map_step == 4) out[3] = c[3];
        } else if (base == 3) {
            out[0] = out[1] = out[2] = p[0];
        } else if (step == 2) {
            const int v = p[0] | p[1] << 8;
            out[0] = static_cast<std::uint8_t>((v >> 10 & 31) * 255 / 31);
            out[1] = static_cast<std::uint8_t>((v >> 5 & 31) * 255 / 31);
            out[2] = static_cast<std::uint8_t>((v & 31) * 255 / 31);
        } else {
            out[0] = p[2], out[1] = p[1], out[2] = p[0];
            if (step == 4) out[3] = p[3];
        }
    };
    std::size_t done = 0;
    const auto place = [&](std::size_t i) {
        std::size_t x = i % static_cast<std::size_t>(width), y = i / static_cast<std::size_t>(width);
        if (attributes & 0x10) x = static_cast<std::size_t>(width) - 1 - x;
        if (!(attributes & 0x20)) y = static_cast<std::size_t>(height) - 1 - y;
        return image.rgba.data() + (y * static_cast<std::size_t>(width) + x) * 4;
    };
    if (!packed) {
        for (; done < count; ++done, at += step) pixel(at, place(done));
    } else {
        while (done < count) {
            if (at >= data.size()) return bad_image("the image file is too short.");
            const unsigned head = bytes[at++];
            const std::size_t run = std::min<std::size_t>((head & 127) + 1, count - done);
            const bool repeat = (head & 128) != 0;
            if (data.size() - at < (repeat ? step : step * run)) return bad_image("the image file is too short.");
            for (std::size_t i = 0; i < run; ++i) pixel(repeat ? at : at + i * step, place(done++));
            at += repeat ? step : step * run;
        }
    }
    return image;
}

} // namespace

Result<Image> decode_image(std::string_view data) {
    SPLINE_ZONE("decode_image");
    const bool jpg = data.starts_with("\xFF\xD8\xFF"), png = data.starts_with("\x89PNG");
    Image image;
    if (jpg || png) {
        if (data.size() > (std::size_t{256} << 20)) return bad_image("the image file is too large.");
        const auto* bytes = reinterpret_cast<const stbi_uc*>(data.data());
        const int size = static_cast<int>(data.size());
        int channels = 0;
        const std::unique_ptr<stbi_uc, void (*)(void*)> pixels(stbi_load_from_memory(bytes, size, &image.width, &image.height, &channels, 4), stbi_image_free);
        if (!pixels) return bad_image(std::string("the image is damaged or unusual (") + stbi_failure_reason() + ").");
        image.rgba.assign(pixels.get(), pixels.get() + static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * 4);
    } else {
        auto tga = decode_tga(data);
        if (!tga) return tga;
        image = std::move(*tga);
    }
    for (std::size_t i = 3; i < image.rgba.size() && !image.has_alpha; i += 4) image.has_alpha = image.rgba[i] != 255;
    return image;
}

bool cut_out(const Image& image) {
    if (!image.has_alpha) return false;
    std::size_t clear = 0;
    const std::size_t all = image.rgba.size() / 4;
    for (std::size_t i = 0; i < all; ++i) clear += image.rgba[i * 4 + 3] < 128;
    return clear > all / 50 && clear < all - all / 50;
}

Image shrink(const Image& image, int side) {
    const int largest = std::max(image.width, image.height);
    if (largest <= side) return image;
    Image out;
    out.has_alpha = image.has_alpha;
    out.width = std::max(1, image.width * side / largest);
    out.height = std::max(1, image.height * side / largest);
    out.rgba.resize(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * 4);
    for (int y = 0; y < out.height; ++y) {
        const int y0 = y * image.height / out.height, y1 = std::max(y0 + 1, (y + 1) * image.height / out.height);
        for (int x = 0; x < out.width; ++x) {
            const int x0 = x * image.width / out.width, x1 = std::max(x0 + 1, (x + 1) * image.width / out.width);
            std::uint32_t sum[4] = {};
            for (int sy = y0; sy < y1; ++sy) {
                const std::uint8_t* p = image.rgba.data() + (static_cast<std::size_t>(sy) * static_cast<std::size_t>(image.width) + static_cast<std::size_t>(x0)) * 4;
                for (int sx = x0; sx < x1; ++sx, p += 4) {
                    for (int c = 0; c < 4; ++c) sum[c] += p[c];
                }
            }
            const auto n = static_cast<std::uint32_t>((y1 - y0) * (x1 - x0));
            std::uint8_t* target = out.rgba.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(out.width) + static_cast<std::size_t>(x)) * 4;
            for (int c = 0; c < 4; ++c) target[c] = static_cast<std::uint8_t>(sum[c] / n);
        }
    }
    return out;
}

std::string encode_png(const Image& image) {
    std::string out;
    stbi_write_png_to_func([](void* context, void* data, int size) { static_cast<std::string*>(context)->append(static_cast<const char*>(data), static_cast<std::size_t>(size)); },
                           &out, image.width, image.height, 4, image.rgba.data(), image.width * 4);
    return out;
}


std::string encode_jpg(const Image& image) {
    std::string out;
    stbi_write_jpg_to_func([](void* context, void* data, int size) { static_cast<std::string*>(context)->append(static_cast<const char*>(data), static_cast<std::size_t>(size)); },
                           &out, image.width, image.height, 4, image.rgba.data(), 95);
    return out;
}

std::string encode_tga(const Image& image, bool transparent) {
    std::string out(18, '\0');
    out[2] = 2; // colours, not packed
    out[12] = static_cast<char>(image.width & 255), out[13] = static_cast<char>(image.width >> 8);
    out[14] = static_cast<char>(image.height & 255), out[15] = static_cast<char>(image.height >> 8);
    out[16] = transparent ? 32 : 24;
    if (transparent) out[17] = 8; // bits for it
    // From the bottom up, because the original game ignores the flag for the other order (LoadTGA in tr_image.c).
    const auto row = static_cast<std::size_t>(image.width) * 4;
    for (int y = image.height - 1; y >= 0; --y) {
        const std::uint8_t* p = image.rgba.data() + static_cast<std::size_t>(y) * row;
        for (int x = 0; x < image.width; ++x, p += 4) {
            out += {static_cast<char>(p[2]), static_cast<char>(p[1]), static_cast<char>(p[0])};
            if (transparent) out += static_cast<char>(p[3]);
        }
    }
    return out;
}

Image stretch(const Image& image, int width, int height) {
    Image out;
    out.width = width, out.height = height;
    out.rgba.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
    for (int y = 0; y < height; ++y) {
        const int y0 = y * image.height / height, y1 = std::max(y0 + 1, (y + 1) * image.height / height);
        for (int x = 0; x < width; ++x) {
            const int x0 = x * image.width / width, x1 = std::max(x0 + 1, (x + 1) * image.width / width);
            for (std::size_t c = 0; c < 4; ++c) {
                int sum = 0;
                for (int sy = y0; sy < y1; ++sy)
                    for (int sx = x0; sx < x1; ++sx) sum += image.rgba[(static_cast<std::size_t>(sy) * static_cast<std::size_t>(image.width) + static_cast<std::size_t>(sx)) * 4 + c];
                out.rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4 + c] = static_cast<std::uint8_t>(sum / ((y1 - y0) * (x1 - x0)));
            }
        }
    }
    return out;
}

Image fit_picture(const Image& image, double ratio, int size, PictureFit fit) {
    if (image.width < 1 || image.height < 1 || !(ratio > 0.01 && ratio < 100) || size < 1) return {};
    int w = image.width, h = image.height;
    // The part that is seen. Small pictures are not made larger than they are.
    if (fit == PictureFit::cut) {
        if (w > h * ratio) w = std::max(static_cast<int>(h * ratio + 0.5), 1);
        else h = std::max(static_cast<int>(w / ratio + 0.5), 1);
    }
    while (size > 64 && size > std::max(w, h)) size /= 2;
    Image part{w, h, {}, false};
    part.rgba.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4);
    const int left = (image.width - w) / 2, top = (image.height - h) / 2;
    for (int y = 0; y < h; ++y) {
        const std::uint8_t* from = image.rgba.data() + (static_cast<std::size_t>(y + top) * static_cast<std::size_t>(image.width) + static_cast<std::size_t>(left)) * 4;
        std::uint8_t* to = part.rgba.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4;
        for (int x = 0; x < w; ++x, from += 4, to += 4) {
            for (int c = 0; c < 3; ++c) to[c] = static_cast<std::uint8_t>(from[c] * from[3] / 255); // over black
            to[3] = 255;
        }
    }
    if (fit != PictureFit::whole) return stretch(part, size, size);
    const double shape = static_cast<double>(w) / h / ratio; // above 1 it is too wide
    const int in_w = std::clamp(static_cast<int>(size * std::min(shape, 1.0) + 0.5), 1, size), in_h = std::clamp(static_cast<int>(size / std::max(shape, 1.0) + 0.5), 1, size);
    const Image small = stretch(part, in_w, in_h);
    Image out{size, size, {}, false};
    out.rgba.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4);
    for (std::size_t i = 3; i < out.rgba.size(); i += 4) out.rgba[i] = 255;
    for (int y = 0; y < in_h; ++y) {
        const auto row = static_cast<std::ptrdiff_t>(in_w) * 4;
        std::copy_n(small.rgba.begin() + y * row, row, out.rgba.begin() + (static_cast<std::ptrdiff_t>(y + (size - in_h) / 2) * size + (size - in_w) / 2) * 4);
    }
    return out;
}

} // namespace spline
