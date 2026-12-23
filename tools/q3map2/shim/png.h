#pragma once
// The part of libpng that q3map2 uses, on top of stb_image. Every picture comes
// out as four bytes for each point, which is what q3map2 asks libpng for.
#include <csetjmp>
#include <cstddef>
#include <vector>

using png_byte = unsigned char;
using png_size_t = std::size_t;
using png_uint_32 = unsigned;
struct png_struct;
using png_read_function = void (*)(png_struct*, png_byte*, png_size_t);
struct png_struct {
    std::jmp_buf jump;
    void* io = nullptr;
    png_read_function read = nullptr;
    int width = 0, height = 0;
    unsigned char* pixels = nullptr;
};
struct png_info {};

inline constexpr int PNG_COLOR_TYPE_GRAY = 0, PNG_COLOR_TYPE_RGB = 2, PNG_COLOR_TYPE_PALETTE = 3, PNG_COLOR_TYPE_RGB_ALPHA = 6;
inline constexpr int PNG_INFO_tRNS = 16, PNG_FILLER_AFTER = 1;
#define PNG_LIBPNG_VER_STRING ""
#define png_jmpbuf(png) ((png)->jump)

inline int png_sig_cmp(const png_byte* data, png_size_t, png_size_t count) {
    static constexpr png_byte signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    for (png_size_t i = 0; i < count; ++i) {
        if (data[i] != signature[i]) return 1;
    }
    return 0;
}
inline png_struct* png_create_read_struct(const char*, void*, void*, void*) { return new png_struct; }
inline png_info* png_create_info_struct(png_struct*) { return new png_info; }
inline void* png_get_io_ptr(png_struct* png) { return png->io; }
inline void png_set_read_fn(png_struct* png, void* io, png_read_function read) { png->io = io, png->read = read; }
inline void png_get_IHDR(png_struct* png, png_info*, png_uint_32* w, png_uint_32* h, int* depth, int* type, void*, void*, void*) {
    *w = static_cast<unsigned>(png->width), *h = static_cast<unsigned>(png->height), *depth = 8, *type = PNG_COLOR_TYPE_RGB_ALPHA;
}
inline int png_get_valid(png_struct*, png_info*, int) { return 0; }
inline void png_set_expand(png_struct*) {}
inline void png_set_strip_16(png_struct*) {}
inline void png_set_filler(png_struct*, unsigned, int) {}
void png_read_info(png_struct* png, png_info*);
void png_read_image(png_struct* png, png_byte** rows);
void png_destroy_read_struct(png_struct** png, png_info** info, png_info** end);
