#pragma once
// Decodes the image types the games use, from memory. Input is hostile.
#include "core/result.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

struct Image {
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgba; // rows from top to bottom
    bool has_alpha = false;         // some pixel is not opaque
};

// Whether the transparency is a shape, such as a leaf or a sign, and not a leftover.
bool cut_out(const Image& image);

constexpr int max_image_side = 8192;

// TGA, JPG and PNG. The contents decide, not the file name.
Result<Image> decode_image(std::string_view data);

// Smaller copy that fits into a square, by averaging. Never enlarges.
Image shrink(const Image& image, int side);

std::string encode_png(const Image& image);
// Without transparency, as the games want their level pictures, unless it is asked for.
std::string encode_tga(const Image& image, bool transparent = false);
std::string encode_jpg(const Image& image);
Image stretch(const Image& image, int width, int height); // the average of what each new pixel covers

// How a picture gets another shape: its edges are cut off, or it gets black
// bars, or it is pulled. Nothing of it is transparent afterwards.
enum class PictureFit { cut, whole, stretch };
// ratio is width by height as it is shown. The new picture has size by size pixels.
Image fit_picture(const Image& image, double ratio, int size, PictureFit fit);

} // namespace spline
