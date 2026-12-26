#pragma once
// Small pictures for the asset browser, made without a graphics card and kept
// on disk.
#include "core/result.h"
#include "vfs/image.h"
#include "vfs/model.h"
#include "vfs/shader_index.h"

#include <functional>

namespace spline {

constexpr int thumbnail_side = 128;

// Draws a model from the front, a little from above, turned by so many degrees.
// The function gives the picture for a texture name, or null.
Image draw_model(const Model& model, const std::function<const Image*(const std::string&)>& texture, int side = thumbnail_side, double turn = 0);

// For a file or a shader name. Looks into the cache folder first and stores
// new ones there. An empty folder turns the cache off.
Result<Image> make_thumbnail(const Vfs& vfs, const ShaderIndex& shaders, const std::string& name, const std::filesystem::path& cache);

// A large one, with what there is to say about the thing. Not kept on disk.
struct Preview {
    Image image;
    int width = 0, height = 0;  // of the real picture
    Vec3 size;                  // of a model, in units
    std::size_t triangles = 0;
};
Result<Preview> make_preview(const Vfs& vfs, const ShaderIndex& shaders, const std::string& name, int side, double turn = 0);

} // namespace spline
