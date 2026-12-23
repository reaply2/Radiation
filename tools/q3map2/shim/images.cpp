// Reads JPEG and PNG pictures for q3map2 with stb_image.
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "png.h"
#include "stb_image.h"

#include <cstring>

// Instead of tools/quake3/common/jpeg.cpp. The caller frees the picture with free().
int LoadJPGBuff(void* data, int size, unsigned char** pixels, int* width, int* height) {
    int channels = 0;
    *pixels = stbi_load_from_memory(static_cast<const stbi_uc*>(data), size, width, height, &channels, 4);
    if (*pixels) return 0;
    *pixels = reinterpret_cast<unsigned char*>(strdup(stbi_failure_reason()));
    return -1;
}

void png_read_info(png_struct* png, png_info*) {
    // The reader gives zeros past the end, so stop at the closing chunk.
    std::vector<png_byte> data(8);
    png->read(png, data.data(), 8);
    for (;;) {
        png_byte head[8] = {};
        png->read(png, head, 8);
        const std::size_t length = std::size_t{head[0]} << 24 | std::size_t{head[1]} << 16 | std::size_t{head[2]} << 8 | head[3];
        if (length > (64u << 20) || head[4] == 0) break;
        const std::size_t at = data.size();
        data.insert(data.end(), head, head + 8);
        data.resize(at + 8 + length + 4);
        png->read(png, data.data() + at + 8, length + 4);
        if (std::memcmp(head + 4, "IEND", 4) == 0) break;
    }
    int channels = 0;
    png->pixels = stbi_load_from_memory(data.data(), static_cast<int>(data.size()), &png->width, &png->height, &channels, 4);
    if (!png->pixels) std::longjmp(png->jump, 1);
}

void png_read_image(png_struct* png, png_byte** rows) {
    const std::size_t row = static_cast<std::size_t>(png->width) * 4;
    for (int y = 0; y < png->height; ++y) std::memcpy(rows[y], png->pixels + static_cast<std::size_t>(y) * row, row);
}

void png_destroy_read_struct(png_struct** png, png_info** info, png_info** end) {
    if (info) delete *info, *info = nullptr;
    if (end) delete *end, *end = nullptr;
    if (*png) stbi_image_free((*png)->pixels);
    delete *png;
    *png = nullptr;
}
