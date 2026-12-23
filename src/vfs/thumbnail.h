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

// Draws a model from the front, a little from above. The function gives the
// picture for a texture name, or null.
Image draw_model(const Model& model, const std::function<const Image*(const std::string&)>& texture, int side = thumbnail_side);

// For a file or a shader name. Looks into the cache folder first and stores
// new ones there. An empty folder turns the cache off.
Result<Image> make_thumbnail(const Vfs& vfs, const ShaderIndex& shaders, const std::string& name, const std::filesystem::path& cache);

} // namespace spline
