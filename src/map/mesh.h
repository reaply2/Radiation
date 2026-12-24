#pragma once
// Turns brushes and patches into triangles. No OpenGL here.
#include "map/document.h"

#include <cstdint>
#include <vector>

namespace spline {

struct MeshVertex {
    float position[3];
    std::int16_t normal[3];
    // 1 when uv counts pixels of the texture and must be divided by its size,
    // so geometry does not depend on textures that are still loading.
    // Negative on a second texture, from half to all for how much of it shows.
    std::int16_t in_pixels;
    float uv[2];
};
static_assert(sizeof(MeshVertex) == 28);

constexpr ShaderId blend_shader = UINT32_MAX; // the texture of blend_of(patch)
struct MeshPart {
    ShaderId shader = 0;
    std::uint32_t first = 0, count = 0; // range in indices
};

struct Mesh {
    std::vector<MeshVertex> vertices;
    std::vector<std::uint32_t> indices; // triangles, counter-clockwise from outside
    std::vector<std::uint32_t> edges;   // pairs, for outlines
    std::vector<MeshPart> parts;        // one per texture
    Aabb bounds;

    void clear();
};

// Replaces the contents of the mesh and reuses its memory. With blends, a
// painted patch gets a second layer just above the first.
void build_mesh(const Primitive& primitive, Mesh& mesh, bool blends = false);

// How a side maps a point to texture coordinates: u = dot(s, p) + s0.
struct TextureProjection {
    Vec3 s, t;
    double s0 = 0, t0 = 0;
    bool in_pixels = true;
};
TextureProjection texture_projection(const Face& face, FaceFormat format);

} // namespace spline
