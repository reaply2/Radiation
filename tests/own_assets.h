#pragma once
// Pictures, a model and a sound that a user could have.
#include "temp_dir.h"
#include "vfs/image.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <string>

inline void write_own_assets(const TempDir& dir) {
    const auto paint = [](int size, auto&& color) {
        spline::Image image;
        image.width = image.height = size;
        for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
            const std::array<int, 4> c = color(x, y);
            for (const int v : c) image.rgba.push_back(static_cast<std::uint8_t>(v));
        }
        for (std::size_t i = 3; i < image.rgba.size(); i += 4) image.has_alpha |= image.rgba[i] < 255;
        return encode_png(image);
    };
    dir.write("mine/Blue Bricks.png", paint(200, [](int x, int y) { const bool gap = y % 25 < 3 || (x + y / 25 % 2 * 25) % 50 < 3; return gap ? std::array{170, 170, 165, 255} : std::array{50 + (y / 25 * 13 + x / 50 * 7) % 30, 90, 150, 255}; }));
    dir.write("mine/lattice.png", paint(64, [](int x, int y) { return (x + y) % 32 < 7 || (x - y + 64) % 32 < 7 ? std::array{120, 80, 40, 255} : std::array{0, 0, 0, 0}; }));
    dir.write("mine/planks.png", paint(64, [](int, int y) { return y % 16 < 2 ? std::array{60, 40, 20, 255} : std::array{150 + y / 16 * 12, 105, 60, 255}; }));
    dir.write("mine/crate.mtl", "newmtl wood\nmap_Kd planks.png\n");
    dir.write("mine/crate.obj", "mtllib crate.mtl\nv 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nv 0 0 1\nv 1 0 1\nv 1 1 1\nv 0 1 1\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nusemtl wood\nf 5/1 6/2 7/3 8/4\nf 2/1 1/2 4/3 3/4\nf 6/1 2/2 3/3 7/4\nf 1/1 5/2 8/3 4/4\nf 8/1 7/2 3/3 4/4\nf 1/1 2/2 6/3 5/4\n");
    std::string wav = "RIFF";
    const auto number = [&](std::uint32_t v, int width) { for (int i = 0; i < width; ++i) wav += static_cast<char>(v >> i * 8 & 255); };
    constexpr std::uint32_t frames = 22050;
    number(36 + frames * 4, 4), wav += "WAVEfmt ", number(16, 4), number(1, 2), number(2, 2), number(44100, 4), number(44100 * 4, 4), number(4, 2), number(16, 2), wav += "data", number(frames * 4, 4);
    for (std::uint32_t i = 0; i < frames; ++i) for (int side = 0; side < 2; ++side) number(static_cast<std::uint32_t>(static_cast<std::int16_t>(9000 * std::sin(i * 0.0627) * std::exp(-static_cast<double>(i) / 6000))) & 65535u, 2);
    dir.write("mine/bell.wav", wav);
}
