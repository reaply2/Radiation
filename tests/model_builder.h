#pragma once
// Makes a small MD3 or MDC file in memory: one square, facing up.
#include <cstdint>
#include <cstring>
#include <string>

inline std::string make_model(bool mdc = false, const std::string& shader = "models/test/plate.tga") {
    std::string out;
    const auto i32 = [&](std::int32_t v) { out.append(reinterpret_cast<const char*>(&v), 4); };
    const auto i16 = [&](std::int16_t v) { out.append(reinterpret_cast<const char*>(&v), 2); };
    const auto f32 = [&](float v) { out.append(reinterpret_cast<const char*>(&v), 4); };
    const auto name = [&](std::string s) {
        s.resize(64);
        out += s;
    };
    out += mdc ? "IDPC" : "IDP3";
    i32(mdc ? 2 : 15);
    name("test");
    for (const int v : {0, 1, 0, 1, 0}) i32(v); // flags, frames, tags, surfaces, skins
    const int header = mdc ? 112 : 108;
    i32(header), i32(header), i32(header);
    if (mdc) i32(header);
    const int surface = mdc ? 124 : 108, shaders = surface, triangles = shaders + 68, uv = triangles + 24, vertices = uv + 32, end = vertices + 32;
    i32(header + end);
    out += mdc ? "IDPC" : "IDP3";
    name("plate");
    i32(0);
    i32(mdc ? 0 : 1);
    if (mdc) i32(1);
    i32(1), i32(4), i32(2);
    i32(triangles), i32(shaders), i32(uv), i32(vertices);
    if (mdc) i32(end), i32(end), i32(end);
    i32(end);
    name(shader);
    i32(0);
    for (const int v : {0, 2, 1, 0, 3, 2}) i32(v); // clockwise from above
    for (const float v : {0.f, 0.f, 1.f, 0.f, 1.f, 1.f, 0.f, 1.f}) f32(v);
    const std::int16_t corners[4][2] = {{-16, -16}, {16, -16}, {16, 16}, {-16, 16}};
    for (const auto& c : corners) {
        i16(static_cast<std::int16_t>(c[0] * 64)), i16(static_cast<std::int16_t>(c[1] * 64)), i16(0);
        i16(0); // straight up
    }
    return out;
}
