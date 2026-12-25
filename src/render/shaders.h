#pragma once
// The GLSL programs of the map renderer.
namespace spline::glsl {

// The faces of tr_sky.c, MakeSkyVec.
#define SPLINE_GLSL_SKY R"(
vec3 sky(vec3 d) {
    vec3 a = abs(d);
    vec3 at;
    if (a.x >= a.y && a.x >= a.z) at = d.x > 0 ? vec3(-d.y, d.z, 0) / a.x : vec3(d.y, d.z, 0) / a.x;
    else if (a.y >= a.z) at = d.y > 0 ? vec3(d.x, d.z, 0) / a.y : vec3(-d.x, d.z, 0) / a.y;
    else at = d.z > 0 ? vec3(-d.y, -d.x, 0) / a.z : vec3(-d.y, d.x, 0) / a.z;
    float face = a.x >= a.y && a.x >= a.z ? (d.x > 0 ? 0 : 1) : a.y >= a.z ? (d.y > 0 ? 2 : 3) : (d.z > 0 ? 4 : 5);
    return texture(sky_box, vec3(at.x * 0.5 + 0.5, 0.5 - at.y * 0.5, face)).rgb;
}
)"

inline constexpr const char* surface_vertex = R"(#version 450 core
layout(location = 0) in vec3 position;
layout(location = 1) in vec4 normal; // w is 1 when uv counts pixels
layout(location = 2) in vec2 uv;
layout(location = 3) in vec4 row0;
layout(location = 4) in vec4 row1;
layout(location = 5) in vec4 row2;
layout(location = 6) in vec4 color;
layout(location = 7) in uvec2 info; // first vertex, flags
uniform mat4 to_clip;
uniform vec2 texture_size;
uniform vec4 motion; // scale, shift
uniform float turn;
out vec3 world;
out vec3 world_normal;
out vec2 st;
out vec4 tint;
flat out uint flags;
out float cover; // of a second texture on a patch
void main() {
    vec4 p = vec4(position, 1);
    world = vec3(dot(row0, p), dot(row1, p), dot(row2, p));
    world_normal = vec3(dot(row0.xyz, normal.xyz), dot(row1.xyz, normal.xyz), dot(row2.xyz, normal.xyz));
    cover = normal.w < -0.25 ? -normal.w * 2 - 1 : 1;
    st = normal.w > 0.5 ? uv / texture_size : uv;
    if (turn != 0) {
        vec2 d = st - 0.5;
        st = vec2(d.x * cos(turn) - d.y * sin(turn), d.x * sin(turn) + d.y * cos(turn)) + 0.5;
    }
    st = st * motion.xy + motion.zw;
    tint = color;
    flags = info.y;
    gl_Position = to_clip * vec4(world, 1);
})";

inline constexpr const char* surface_fragment = R"(#version 450 core
in vec3 world;
in vec3 world_normal;
in vec2 st;
in vec4 tint;
flat in uint flags;
in float cover;
layout(binding = 0) uniform sampler2D picture;
layout(binding = 1) uniform sampler2DArray sky_box;
layout(std140, binding = 0) uniform Lights {
    vec4 light_place[32]; // w is the brightness
    vec4 light_color[32]; // w is the fade, or 0 for squared
};
uniform int light_count;
uniform int mode; // 0 textured, 1 lit, 2 flat, 3 overdraw
uniform int kind; // 0 picture, 1 sky clouds, 2 sky box, 3 fog, 4 no picture
uniform vec4 base_color; // of the material, a is its opacity
uniform vec2 alpha_test; // limit, 1 to keep what is above, -1 below, 0 off
uniform vec3 eye;
uniform float sky_time;
uniform float brightness;
out vec4 result;
)" SPLINE_GLSL_SKY R"(
void main() {
    if (cover < 0.999) {
        // A fine pattern instead of real mixing, so that no order is needed.
        const float limits[16] = float[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
        ivec2 at = ivec2(gl_FragCoord.xy) & 3;
        if (cover * 16 <= limits[at.y * 4 + at.x] + 0.5) discard;
    }
    if (mode == 3) {
        result = vec4(0.10, 0.045, 0.02, 1);
        return;
    }
    vec3 to_eye = eye - world;
    vec3 n = normalize(world_normal);
    if (!gl_FrontFacing) n = -n;
    float shade = 0.72 + 0.16 * n.z + 0.12 * abs(n.x);
    if (kind == 0) shade *= brightness;
    vec4 c;
    if (kind == 2) {
        c = vec4(sky(-to_eye), 1);
        shade = 1;
    } else if (kind == 1) {
        vec3 d = normalize(-to_eye);
        c = vec4(texture(picture, d.xy / (abs(d.z) + 0.25) + sky_time).rgb, 1);
        shade = 1;
    } else if (kind == 3) {
        c = vec4(base_color.rgb, 0.35);
        shade = 1;
    } else if (mode == 2 || kind == 4) {
        c = vec4(base_color.rgb * 1.25 * tint.rgb, base_color.a);
    } else {
        c = texture(picture, st);
        // The picture alone decides what is cut out, as in the game. How clear the editor shows it comes after that.
        if (kind == 0 && mode != 2 && alpha_test.y != 0 && (c.a - alpha_test.x) * alpha_test.y <= 0) discard;
        c *= vec4(tint.rgb, base_color.a);
    }
    if (mode == 1 && kind == 0) {
        vec3 light = vec3(0.045 + 0.015 * n.z);
        for (int i = 0; i < light_count; ++i) {
            vec3 d = light_place[i].xyz - world;
            float far = length(d);
            float angle = max(dot(d, n) / max(far, 0.01), 0);
            float fade = light_color[i].w;
            float power = fade > 0 ? max(light_place[i].w * 0.9375 - far * fade, 0) : light_place[i].w * 7500 / max(far * far, 256);
            light += light_color[i].rgb * power / 255 * (0.35 + 0.65 * angle) * step(0.0001, angle);
        }
        // The game multiplies compiled light by four, and scales what gets too
        // bright back by its largest part (R_ColorShiftLightingBytes in tr_bsp.c).
        light *= 4;
        c.rgb *= light / max(max(light.r, max(light.g, light.b)), 1) * brightness;
    } else {
        c.rgb *= shade;
    }
    if ((flags & 1u) != 0u) c = vec4(mix(c.rgb, vec3(1.0, 0.55, 0.15), 0.28), max(c.a, 0.5));
    result = c;
})";

// The compiled map with its light, and no textures.
inline constexpr const char* compiled_vertex = R"(#version 450 core
layout(location = 0) in vec3 position;
layout(location = 1) in vec3 light;
layout(location = 2) in vec4 color;
uniform mat4 to_clip;
out vec3 place;
out vec4 tint;
void main() {
    place = light;
    tint = color;
    gl_Position = to_clip * vec4(position, 1);
})";

inline constexpr const char* compiled_fragment = R"(#version 450 core
in vec3 place;
in vec4 tint;
layout(binding = 0) uniform sampler2DArray lights;
out vec4 result;
void main() {
    vec3 c = place.z < 0 ? tint.rgb : texture(lights, place).rgb;
    // As bright as in the game, see R_ColorShiftLightingBytes in tr_bsp.c.
    c *= 4;
    result = vec4(c / max(max(c.r, max(c.g, c.b)), 1), 1);
})";

// The compiled map as the game shows it: textures with the light of the compiler.
inline constexpr const char* game_vertex = R"(#version 450 core
layout(location = 0) in vec3 position;
layout(location = 1) in vec3 light;
layout(location = 2) in vec4 color;
layout(location = 3) in vec2 uv;
uniform mat4 to_clip;
uniform vec4 motion; // scale, shift
uniform float turn;
out vec3 world;
out vec3 place;
out vec4 tint;
out vec2 st;
void main() {
    world = position;
    place = light;
    tint = color;
    st = uv;
    if (turn != 0) {
        vec2 d = st - 0.5;
        st = vec2(d.x * cos(turn) - d.y * sin(turn), d.x * sin(turn) + d.y * cos(turn)) + 0.5;
    }
    st = st * motion.xy + motion.zw;
    gl_Position = to_clip * vec4(position, 1);
})";

inline constexpr const char* game_fragment = R"(#version 450 core
in vec3 world;
in vec3 place;
in vec4 tint;
in vec2 st;
layout(binding = 0) uniform sampler2D picture;
layout(binding = 1) uniform sampler2DArray sky_box;
layout(binding = 2) uniform sampler2DArray lights;
uniform int kind; // 0 picture, 1 sky clouds, 2 sky box, 5 as bright as its picture
uniform int over; // the alpha of the corners counts
uniform float opacity;
uniform vec2 alpha_test;
uniform vec3 eye;
uniform float clouds; // their height
uniform vec4 motion;
out vec4 result;
)" SPLINE_GLSL_SKY R"(
void main() {
    vec3 d = world - eye;
    if (kind == 2) {
        result = vec4(sky(d), 1);
        return;
    }
    if (kind == 1) {
        // The clouds are a shell around a planet, R_InitSkyTexCoords in tr_sky.c.
        d = normalize(d);
        const float radius = 4096;
        float p = -d.z * radius + sqrt(d.z * d.z * radius * radius + 2 * radius * clouds + clouds * clouds);
        vec3 v = normalize(d * p + vec3(0, 0, radius));
        result = vec4(texture(picture, acos(clamp(v.xy, -1, 1)) * motion.xy + motion.zw).rgb, 1);
        return;
    }
    vec4 c = texture(picture, st);
    if (alpha_test.y != 0 && (c.a - alpha_test.x) * alpha_test.y <= 0) discard;
    c.a *= opacity;
    if (over == 1) c.a = tint.a;
    if (kind == 0) {
        vec3 l = (place.z < 0 ? tint.rgb : texture(lights, place).rgb) * 4;
        c.rgb *= l / max(max(l.r, max(l.g, l.b)), 1);
    }
    result = c;
})";

// Thin lines, one pixel wide, for the wireframe and the edges of everything.
inline constexpr const char* line_fragment = R"(#version 450 core
in vec4 tint;
in vec3 world;
uniform vec4 base_color;
out vec4 result;
void main() { result = vec4(base_color.rgb * tint.rgb, base_color.a); })";

inline constexpr const char* line_vertex = R"(#version 450 core
layout(location = 0) in vec3 position;
layout(location = 3) in vec4 row0;
layout(location = 4) in vec4 row1;
layout(location = 5) in vec4 row2;
layout(location = 6) in vec4 color;
uniform mat4 to_clip;
uniform vec2 pull; // moves lines a little towards the camera
out vec4 tint;
out vec3 world;
void main() {
    vec4 p = vec4(position, 1);
    world = vec3(dot(row0, p), dot(row1, p), dot(row2, p));
    tint = color;
    gl_Position = to_clip * vec4(world, 1);
    gl_Position.z = gl_Position.z * pull.x + pull.y;
})";

// Outlines with a chosen width in pixels and soft sides. Each line becomes a
// rectangle, because the core profile has no wide lines.
inline constexpr const char* outline_vertex = R"(#version 450 core
layout(location = 3) in vec4 row0;
layout(location = 4) in vec4 row1;
layout(location = 5) in vec4 row2;
layout(location = 7) in uvec2 info;
layout(std430, binding = 1) readonly buffer Vertices { float vertex_data[]; };
layout(std430, binding = 2) readonly buffer Edges { uint edge_data[]; };
uniform mat4 to_clip;
uniform vec2 screen;
uniform float width;
uniform vec2 pull;
out float across;
vec4 corner(uint i) {
    uint at = (info.x + edge_data[i]) * 7u;
    vec4 p = vec4(vertex_data[at], vertex_data[at + 1u], vertex_data[at + 2u], 1);
    return to_clip * vec4(dot(row0, p), dot(row1, p), dot(row2, p), 1);
}
void main() {
    uint edge = uint(gl_VertexID) / 6u;
    int place = gl_VertexID % 6;
    vec4 a = corner(edge * 2u), b = corner(edge * 2u + 1u);
    // Cut at the near plane, or points behind the camera turn the line around.
    float limit = 0.5;
    if (a.w < limit && b.w < limit) {
        gl_Position = vec4(2, 2, 2, 1);
        across = 0;
        return;
    }
    if (a.w < limit) a = mix(a, b, (limit - a.w) / (b.w - a.w));
    if (b.w < limit) b = mix(b, a, (limit - b.w) / (a.w - b.w));
    vec2 along = (b.xy / b.w - a.xy / a.w) * screen;
    along = length(along) > 1e-4 ? normalize(along) : vec2(1, 0);
    // Two triangles: a-, b-, b+ and a-, b+, a+
    const float sides[6] = float[6](-1, -1, 1, -1, 1, 1);
    const bool lasts[6] = bool[6](false, true, true, false, true, false);
    float side = sides[place];
    bool last = lasts[place];
    vec4 p = last ? b : a;
    float reach = width * 0.5 + 1;
    vec2 offset = vec2(-along.y, along.x) * side * reach + along * (last ? 1 : -1) * width * 0.5;
    p.xy += offset * 2 / screen * p.w;
    p.z = p.z * pull.x + pull.y;
    across = side * reach;
    gl_Position = p;
})";

inline constexpr const char* outline_fragment = R"(#version 450 core
in float across;
uniform vec4 base_color;
uniform float width;
out vec4 result;
void main() { result = vec4(base_color.rgb, base_color.a * clamp(width * 0.5 + 0.5 - abs(across), 0, 1)); })";

// Lines with a colour at each end, two pixels wide.
inline constexpr const char* overlay_vertex = R"(#version 450 core
layout(std430, binding = 1) readonly buffer Lines { uvec4 ends[]; };
uniform mat4 to_clip;
uniform vec2 screen;
out float across;
out vec3 tint;
void main() {
    int i = gl_VertexID / 6 * 2, place = gl_VertexID % 6;
    uvec4 from = ends[i], to = ends[i + 1];
    vec4 a = to_clip * vec4(uintBitsToFloat(from.xyz), 1), b = to_clip * vec4(uintBitsToFloat(to.xyz), 1);
    vec3 ca = unpackUnorm4x8(from.w).rgb, cb = unpackUnorm4x8(to.w).rgb;
    float limit = 0.5;
    tint = ca;
    across = 0;
    if (a.w < limit && b.w < limit) {
        gl_Position = vec4(2, 2, 2, 1);
        return;
    }
    if (a.w < limit) a = mix(a, b, (limit - a.w) / (b.w - a.w));
    else if (b.w < limit) b = mix(b, a, (limit - b.w) / (a.w - b.w));
    vec2 way = (b.xy / b.w - a.xy / a.w) * screen;
    way = dot(way, way) > 1e-6 ? normalize(way) : vec2(1, 0);
    bool second = place == 1 || place == 2 || place == 4;
    float side = place == 0 || place == 1 || place == 3 ? -1.0 : 1.0;
    vec4 p = second ? b : a;
    tint = second ? cb : ca;
    across = side * 1.75;
    gl_Position = p + vec4(vec2(-way.y, way.x) * across * 2.0 / screen * p.w, 0, 0);
    gl_Position.z *= 1.003;
})";

inline constexpr const char* overlay_fragment = R"(#version 450 core
in float across;
in vec3 tint;
uniform float strength;
out vec4 result;
void main() { result = vec4(tint, strength * clamp(1.5 - abs(across), 0, 1)); })";

inline constexpr const char* grid_vertex = R"(#version 450 core
out vec2 place;
void main() {
    place = vec2(gl_VertexID == 1 ? 3 : -1, gl_VertexID == 2 ? 3 : -1);
    gl_Position = vec4(place, 0.5, 1);
})";

inline constexpr const char* grid_fragment = R"(#version 450 core
in vec2 place;
uniform vec3 eye, ahead, across, above; // across and above reach the border of the picture
uniform int axis; // the direction the grid faces: 0 x, 1 y, 2 z
uniform bool flat_view;
uniform float spacing;
uniform vec3 line_color;
out vec4 result;

float lines(vec2 at, float step_size, vec2 pixel) {
    vec2 d = abs(fract(at / step_size - 0.5) - 0.5) * step_size / pixel;
    return 1 - min(min(d.x, d.y), 1);
}

void main() {
    vec3 d = flat_view ? ahead : ahead + across * place.x + above * place.y;
    vec3 at;
    float strength = 1;
    if (flat_view) {
        at = eye + across * place.x + above * place.y;
        gl_FragDepth = 0;
    } else {
        float t = -eye.z / d.z;
        if (!(t > 0) || t > 400000) discard;
        at = eye + d * t;
        gl_FragDepth = 0.9995 / t;
        strength = clamp(abs(d.z) / length(d) * 10, 0, 1);
    }
    vec2 p = axis == 2 ? at.xy : axis == 1 ? at.xz : at.yz;
    vec2 pixel = max(fwidth(p), vec2(1e-6));
    // Three sets of lines, each 8 times wider than the last. They fade in and out
    // with the distance, so that no step is visible.
    float level = max(log2(max(pixel.x, pixel.y) * 7 / spacing) / 3, 0);
    float base = spacing * exp2(3 * floor(level)), t = fract(level);
    float seen = max(max(lines(p, base, pixel) * 0.4 * (1 - t), lines(p, base * 8, pixel) * (0.75 - 0.35 * t)), lines(p, base * 64, pixel) * 0.75);
    vec4 c = vec4(line_color, flat_view ? seen : seen * 0.7);
    vec2 near_axis = 1 - min(abs(p) / pixel / 1.2, 1);
    vec3 first = axis == 0 ? vec3(0.35, 0.75, 0.35) : vec3(0.85, 0.3, 0.3);
    vec3 second = axis == 2 ? vec3(0.35, 0.75, 0.35) : vec3(0.35, 0.5, 0.95);
    if (near_axis.y > 0) c = mix(c, vec4(first, 0.9), near_axis.y);
    if (near_axis.x > 0) c = mix(c, vec4(second, 0.9), near_axis.x);
    result = vec4(c.rgb, c.a * strength);
    if (result.a < 0.01) discard;
})";

} // namespace spline::glsl
