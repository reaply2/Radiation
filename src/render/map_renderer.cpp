#include "render/map_renderer.h"

#include "map/terrain.h"

#include "core/profile.h"
#include "render/shaders.h"

#include <algorithm>
#include <cstring>
#include <numbers>

namespace spline {
namespace {

constexpr int samples = 4;
constexpr std::size_t max_lights = 32;
constexpr std::uint32_t flag_selected = 1;
constexpr std::uint32_t none = UINT32_MAX;
constexpr std::size_t chunk_size = 256;
// Instance 0 does nothing and belongs to the chunks. Objects follow after it.
constexpr std::uint32_t instance_of(std::uint32_t object) { return object + 1; }

enum Pass : std::uint8_t { hidden, solid, sky, see_through };

// What the chunks need to know about a material.
enum Kind : std::uint8_t { kind_solid, kind_tool, kind_blended };
Kind kind_of(const Surface& s) { return s.opacity < 1 || s.blend != BlendMode::none || s.fog ? kind_blended : s.tool ? kind_tool : kind_solid; }

bool outside(const Frustum& frustum, const Aabb& box) {
    if (box.empty()) return true;
    for (int i = 0; i < frustum.count; ++i) {
        const Plane& p = frustum.planes[static_cast<std::size_t>(i)];
        const Vec3 nearest{p.normal.x > 0 ? box.min.x : box.max.x, p.normal.y > 0 ? box.min.y : box.max.y, p.normal.z > 0 ? box.min.z : box.max.z};
        if (dot(p.normal, nearest) > p.dist) return true;
    }
    return false;
}

// Interleaves the bits of a place, so that sorting keeps neighbours together.
std::uint64_t place_code(Vec3 at) {
    std::uint64_t code = 0;
    for (int i = 0; i < 3; ++i) {
        auto v = static_cast<std::uint64_t>(std::clamp(at[i] / 64 + 32768, 0.0, 65535.0));
        for (int bit = 0; bit < 16; ++bit) code |= (v >> bit & 1) << (bit * 3 + i);
    }
    return code;
}

// The meshes of several objects in one piece, made by one worker.
struct Batch {
    std::vector<MeshVertex> vertices;
    std::vector<std::uint32_t> indices, edges;
    std::vector<MeshPart> parts;
    struct Object {
        std::size_t vertices, indices, edges, parts; // where each one ends
    };
    std::vector<Object> objects;
};

void copy_indices(std::vector<std::uint32_t>& to, std::uint32_t first, std::span<const std::uint32_t> data) {
    if (to.size() < first + data.size()) to.resize(first + data.size());
    std::copy(data.begin(), data.end(), to.begin() + first);
}

} // namespace

// ---- ViewTarget

void ViewTarget::release() {
    if (!framebuffer_) return;
    gl::DeleteFramebuffers(1, &framebuffer_);
    gl::DeleteFramebuffers(1, &resolve_);
    gl::DeleteRenderbuffers(1, &color_);
    gl::DeleteRenderbuffers(1, &depth_);
    gl::DeleteTextures(1, &texture_);
    framebuffer_ = 0;
}

bool ViewTarget::resize(int width, int height) {
    width = std::clamp(width, 1, 16384);
    height = std::clamp(height, 1, 16384);
    if (framebuffer_ && width == width_ && height == height_) return false;
    release();
    width_ = width;
    height_ = height;
    gl::CreateRenderbuffers(1, &color_);
    gl::NamedRenderbufferStorageMultisample(color_, samples, GL_RGBA8, width, height);
    gl::CreateRenderbuffers(1, &depth_);
    gl::NamedRenderbufferStorageMultisample(depth_, samples, GL_DEPTH_COMPONENT32F, width, height);
    gl::CreateFramebuffers(1, &framebuffer_);
    gl::NamedFramebufferRenderbuffer(framebuffer_, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color_);
    gl::NamedFramebufferRenderbuffer(framebuffer_, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth_);
    gl::CreateTextures(GL_TEXTURE_2D, 1, &texture_);
    gl::TextureStorage2D(texture_, 1, GL_RGBA8, width, height);
    gl::TextureParameteri(texture_, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl::CreateFramebuffers(1, &resolve_);
    gl::NamedFramebufferTexture(resolve_, GL_COLOR_ATTACHMENT0, texture_, 0);
    return true;
}

void ViewTarget::begin(const std::array<float, 3>& background) {
    const float color[4] = {background[0], background[1], background[2], 1}, farthest = 0;
    gl::BindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    gl::Viewport(0, 0, width_, height_);
    gl::ClearNamedFramebufferfv(framebuffer_, GL_COLOR, 0, color);
    gl::DepthMask(GL_TRUE);
    gl::ClearNamedFramebufferfv(framebuffer_, GL_DEPTH, 0, &farthest);
}

void ViewTarget::finish() {
    gl::BlitNamedFramebuffer(framebuffer_, resolve_, 0, 0, width_, height_, 0, 0, width_, height_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
}

Image ViewTarget::read() const {
    Image image;
    image.width = width_;
    image.height = height_;
    const std::size_t row = static_cast<std::size_t>(width_) * 4;
    std::vector<std::uint8_t> flipped(row * static_cast<std::size_t>(height_));
    gl::BindFramebuffer(GL_READ_FRAMEBUFFER, resolve_);
    gl::PixelStorei(GL_PACK_ALIGNMENT, 1);
    gl::ReadPixels(0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, flipped.data());
    gl::BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    image.rgba.resize(flipped.size());
    for (std::size_t y = 0; y < static_cast<std::size_t>(height_); ++y) std::copy_n(flipped.data() + y * row, row, image.rgba.data() + (static_cast<std::size_t>(height_) - 1 - y) * row);
    for (std::size_t i = 3; i < image.rgba.size(); i += 4) image.rgba[i] = 255;
    return image;
}

// ---- Pool

bool MapRenderer::Pool::reserve(std::size_t items) {
    if (items <= capacity) return false;
    const std::size_t grown = std::max<std::size_t>({items, capacity * 2, 4096});
    GLuint fresh = 0;
    gl::CreateBuffers(1, &fresh);
    gl::NamedBufferStorage(fresh, static_cast<GLsizeiptr>(grown * item_size), nullptr, GL_DYNAMIC_STORAGE_BIT);
    if (buffer) {
        if (used > 0) gl::CopyNamedBufferSubData(buffer, fresh, 0, 0, static_cast<GLsizeiptr>(used * item_size));
        gl::DeleteBuffers(1, &buffer);
    }
    buffer = fresh;
    capacity = grown;
    return true;
}

std::uint32_t MapRenderer::Pool::take(std::uint32_t count, bool& moved) {
    if (const auto it = spare.find(count); it != spare.end() && !it->second.empty()) {
        const std::uint32_t first = it->second.back();
        it->second.pop_back();
        return first;
    }
    if (reserve(used + count)) moved = true;
    const auto first = static_cast<std::uint32_t>(used);
    used += count;
    return first;
}

void MapRenderer::Pool::give_back(std::uint32_t first, std::uint32_t count) {
    if (count > 0) spare[count].push_back(first);
}

void MapRenderer::Pool::clear() {
    used = 0;
    spare.clear();
}

// ---- MapRenderer

Result<std::unique_ptr<MapRenderer>> MapRenderer::create() {
    std::unique_ptr<MapRenderer> r(new MapRenderer);
    if (auto status = r->make_programs(); !status) return status.error();
    r->vertices_.item_size = sizeof(MeshVertex);
    r->indices_.item_size = r->edges_.item_size = sizeof(std::uint32_t);
    gl::CreateVertexArrays(1, &r->surfaces_array_);
    gl::CreateVertexArrays(1, &r->lines_array_);
    gl::CreateVertexArrays(1, &r->empty_array_);
    for (const GLuint array : {r->surfaces_array_, r->lines_array_}) {
        const auto attribute = [&](GLuint index, GLint size, GLenum type, GLboolean normalized, std::size_t offset, GLuint binding) {
            gl::EnableVertexArrayAttrib(array, index);
            gl::VertexArrayAttribFormat(array, index, size, type, normalized, static_cast<GLuint>(offset));
            gl::VertexArrayAttribBinding(array, index, binding);
        };
        attribute(0, 3, GL_FLOAT, GL_FALSE, offsetof(MeshVertex, position), 0);
        attribute(1, 4, GL_SHORT, GL_TRUE, offsetof(MeshVertex, normal), 0);
        attribute(2, 2, GL_FLOAT, GL_FALSE, offsetof(MeshVertex, uv), 0);
        for (GLuint i = 0; i < 3; ++i) attribute(3 + i, 4, GL_FLOAT, GL_FALSE, i * 4 * sizeof(float), 1);
        attribute(6, 4, GL_FLOAT, GL_FALSE, offsetof(Instance, color), 1);
        gl::EnableVertexArrayAttrib(array, 7);
        gl::VertexArrayAttribIFormat(array, 7, 2, GL_UNSIGNED_INT, offsetof(Instance, vertex));
        gl::VertexArrayAttribBinding(array, 7, 1);
        gl::VertexArrayBindingDivisor(array, 1, 1);
    }
    gl::CreateBuffers(1, &r->light_buffer_);
    gl::NamedBufferStorage(r->light_buffer_, max_lights * 2 * 4 * sizeof(float), nullptr, GL_DYNAMIC_STORAGE_BIT);
    r->clear();
    return r;
}

MapRenderer::~MapRenderer() {
    for (GLsync& fence : fences_) {
        if (fence) gl::DeleteSync(fence);
    }
    for (const GLuint buffer : {vertices_.buffer, indices_.buffer, edges_.buffer, instance_buffer_, light_buffer_, command_buffer_}) {
        if (buffer) gl::DeleteBuffers(1, &buffer);
    }
    for (const GLuint array : {surfaces_array_, lines_array_, empty_array_}) gl::DeleteVertexArrays(1, &array);
    for (const Program* program : {&surface_, &line_, &outline_, &grid_, &overlay_, &compiled_, &game_}) gl::DeleteProgram(program->id);
    set_compiled(nullptr);
}

Status MapRenderer::make_programs() {
    struct Source {
        Program* program;
        const char *name, *vertex, *fragment;
        std::vector<std::string_view> uniforms;
    };
    const Source sources[] = {
        {&surface_, "surface", glsl::surface_vertex, glsl::surface_fragment,
         {"to_clip", "texture_size", "motion", "turn", "light_count", "mode", "kind", "base_color", "alpha_test", "eye", "sky_time", "brightness"}},
        {&line_, "line", glsl::line_vertex, glsl::line_fragment, {"to_clip", "pull", "base_color"}},
        {&outline_, "outline", glsl::outline_vertex, glsl::outline_fragment, {"to_clip", "screen", "width", "pull", "base_color"}},
        {&grid_, "grid", glsl::grid_vertex, glsl::grid_fragment, {"eye", "ahead", "across", "above", "axis", "flat_view", "spacing", "line_color"}},
        {&overlay_, "overlay", glsl::overlay_vertex, glsl::overlay_fragment, {"to_clip", "screen", "strength"}},
        {&compiled_, "compiled", glsl::compiled_vertex, glsl::compiled_fragment, {"to_clip"}},
        {&game_, "game", glsl::game_vertex, glsl::game_fragment, {"to_clip", "motion", "turn", "kind", "over", "opacity", "alpha_test", "eye", "clouds"}},
    };
    for (const Source& s : sources) {
        const auto made = make_program(s.name, s.vertex, s.fragment);
        if (!made) return made.error();
        s.program->id = *made;
        for (const std::string_view uniform : s.uniforms) s.program->places[uniform] = gl::GetUniformLocation(*made, uniform.data());
    }
    return {};
}

void MapRenderer::attach_buffers() {
    for (const GLuint array : {surfaces_array_, lines_array_}) {
        gl::VertexArrayVertexBuffer(array, 0, vertices_.buffer, 0, sizeof(MeshVertex));
        gl::VertexArrayVertexBuffer(array, 1, instance_buffer_, 0, sizeof(Instance));
    }
    gl::VertexArrayElementBuffer(surfaces_array_, indices_.buffer);
    gl::VertexArrayElementBuffer(lines_array_, edges_.buffer);
}

void MapRenderer::clear() {
    for (Pool* pool : {&vertices_, &indices_, &edges_}) pool->clear();
    geometry_.clear();
    owns_.clear();
    instances_.clear();
    models_.clear();
    selected_.clear();
    traits_.clear();
    chunks_.clear();
    chunk_of_.clear();
    index_copy_.clear();
    edge_copy_.clear();
    chunks_old_ = true;
    instances_.push_back({{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}, {1, 1, 1, 1}, 0, 0, {}});
    // The box that stands for an entity without a model.
    Mesh mesh;
    Primitive cube;
    Brush brush;
    const auto side = [&](Vec3 n, Vec3 u) {
        const Vec3 v = cross(n, u);
        Face face;
        face.points = {n, n + v, n + u}; // clockwise from outside
        brush.faces.push_back(face);
    };
    side({1, 0, 0}, {0, 1, 0}), side({-1, 0, 0}, {0, 1, 0}), side({0, 1, 0}, {0, 0, 1}), side({0, -1, 0}, {0, 0, 1}), side({0, 0, 1}, {1, 0, 0}), side({0, 0, -1}, {1, 0, 0});
    cube.data = std::move(brush);
    build_mesh(cube, mesh);
    auto box = std::make_shared<Geometry>();
    upload(*box, mesh.vertices, mesh.indices, mesh.edges);
    box->parts.push_back({Materials::plain, box->index, box->indices});
    box_ = std::move(box);
}

void MapRenderer::upload(Geometry& g, std::span<const MeshVertex> vertices, std::span<const std::uint32_t> indices, std::span<const std::uint32_t> edges) {
    bool moved = false;
    const auto send = [&](Pool& pool, const auto& data, std::uint32_t& first, std::uint32_t& count) {
        count = static_cast<std::uint32_t>(data.size());
        first = pool.take(count, moved);
        if (count > 0) gl::NamedBufferSubData(pool.buffer, static_cast<GLintptr>(first * pool.item_size), static_cast<GLsizeiptr>(data.size_bytes()), data.data());
    };
    send(vertices_, vertices, g.vertex, g.vertices);
    send(indices_, indices, g.index, g.indices);
    send(edges_, edges, g.edge, g.edges);
    copy_indices(index_copy_, g.index, indices);
    copy_indices(edge_copy_, g.edge, edges);
    if (moved) attach_buffers();
}

void MapRenderer::release(const Geometry& g) {
    vertices_.give_back(g.vertex, g.vertices);
    indices_.give_back(g.index, g.indices);
    edges_.give_back(g.edge, g.edges);
}

void MapRenderer::set_instance(std::uint32_t object, const Scene& scene) {
    const SceneObject& source = scene.objects()[object];
    Instance& out = instances_[instance_of(object)];
    out = {};
    const bool box = !source.primitive && geometry_[object] == box_;
    const Vec3 half = source.bounds.size() * 0.5;
    const Transform transform = source.primitive ? Transform{} : box ? Transform{{{{half.x, 0, 0}, {0, half.y, 0}, {0, 0, half.z}}}, source.bounds.center()} : source.transform;
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 3; ++c) out.rows[r][c] = static_cast<float>(transform.rows[r][c]);
        out.rows[r][3] = static_cast<float>(transform.origin[static_cast<int>(r)]);
    }
    for (std::size_t i = 0; i < 3; ++i) out.color[i] = box ? source.color[i] : 1.0f;
    out.color[3] = 1;
    out.vertex = geometry_[object] ? geometry_[object]->vertex : 0;
}

void MapRenderer::send_instances(std::uint32_t first, std::uint32_t count) {
    if (instances_.size() > instance_capacity_) {
        instance_capacity_ = std::max<std::size_t>(instances_.size() * 3 / 2, 1024);
        if (instance_buffer_) gl::DeleteBuffers(1, &instance_buffer_);
        gl::CreateBuffers(1, &instance_buffer_);
        gl::NamedBufferStorage(instance_buffer_, static_cast<GLsizeiptr>(instance_capacity_ * sizeof(Instance)), nullptr, GL_DYNAMIC_STORAGE_BIT);
        attach_buffers();
        first = 0;
        count = static_cast<std::uint32_t>(instances_.size());
    }
    if (count > 0) gl::NamedBufferSubData(instance_buffer_, static_cast<GLintptr>(first * sizeof(Instance)), static_cast<GLsizeiptr>(count * sizeof(Instance)), instances_.data() + first);
}

void MapRenderer::update(const Scene& scene, const Scene::Changes& changes, const ShaderTable& shaders, Materials& materials, JobSystem& jobs) {
    SPLINE_ZONE("MapRenderer::update");
    if (!changes.any()) return;
    const std::size_t objects = scene.objects().size();
    geometry_.resize(objects);
    owns_.resize(objects);
    instances_.resize(objects + 1);
    chunk_of_.resize(objects, none);
    chunks_old_ = true;
    traits_.resize(objects, 0);
    for (const auto* list : {&changes.updated, &changes.removed}) {
        for (const std::uint32_t i : *list) traits_[i] = 0;
    }
    const auto drop = [&](std::uint32_t i) {
        touch(i);
        if (geometry_[i] && owns_[i]) release(*geometry_[i]);
        geometry_[i].reset();
        owns_[i] = false;
    };
    for (const std::uint32_t i : changes.removed) {
        drop(i);
        if (chunk_of_[i] == none) continue;
        std::erase(chunks_[chunk_of_[i]].members, i);
        chunk_of_[i] = none;
    }
    // Brushes and patches that keep their size are written over their old place.
    for (const std::uint32_t i : changes.updated) {
        if (!scene.objects()[i].primitive || !owns_[i]) drop(i);
    }

    // Build the meshes on all cores, then send each batch in three uploads.
    std::vector<std::uint32_t> solids, points;
    for (const std::uint32_t i : changes.updated) (scene.objects()[i].primitive ? solids : points).push_back(i);
    constexpr std::size_t batch_size = 256;
    std::vector<Batch> batches((solids.size() + batch_size - 1) / batch_size);
    const auto build = [&](std::size_t from, std::size_t to) {
        Mesh mesh;
        for (std::size_t b = from; b < to; ++b) {
            Batch& batch = batches[b];
            for (std::size_t i = b * batch_size; i < std::min(solids.size(), (b + 1) * batch_size); ++i) {
                build_mesh(*scene.objects()[solids[i]].primitive, mesh, true);
                batch.vertices.insert(batch.vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
                batch.indices.insert(batch.indices.end(), mesh.indices.begin(), mesh.indices.end());
                batch.edges.insert(batch.edges.end(), mesh.edges.begin(), mesh.edges.end());
                batch.parts.insert(batch.parts.end(), mesh.parts.begin(), mesh.parts.end());
                batch.objects.push_back({batch.vertices.size(), batch.indices.size(), batch.edges.size(), batch.parts.size()});
            }
        }
    };
    if (batches.size() > 1) jobs.parallel_for(batches.size(), 1, build);
    else build(0, batches.size());

    std::vector<MaterialId> known(shaders.size(), UINT32_MAX);
    const auto add_parts = [&](Geometry& g, std::span<const MeshPart> parts, const Primitive& primitive) {
        g.parts.reserve(parts.size());
        std::optional<PatchBlend> blend;
        std::size_t layer = 0; // the painted ones come in the order of their textures
        for (const MeshPart& p : parts) {
            if (p.shader == blend_shader) {
                if (!blend && primitive.patch()) blend = blend_of(*primitive.patch());
                if (blend && layer < blend->textures.size() && p.count > 0) g.parts.push_back({materials.find("textures/" + blend->textures[layer]), g.index + p.first, p.count});
                ++layer;
                continue;
            }
            // The map leaves out "textures/", which q3map2 puts in front.
            if (known[p.shader] == UINT32_MAX) known[p.shader] = materials.find("textures/" + shaders.name(p.shader));
            g.parts.push_back({known[p.shader], g.index + p.first, p.count});
        }
    };
    bool moved = false;
    std::size_t totals[3] = {};
    for (const Batch& batch : batches) totals[0] += batch.vertices.size(), totals[1] += batch.indices.size(), totals[2] += batch.edges.size();
    if (vertices_.used == box_->vertices) {
        // A new map: make room once instead of growing step by step.
        moved |= vertices_.reserve(vertices_.used + totals[0]);
        moved |= indices_.reserve(indices_.used + totals[1] * 5 / 2); // and again for the chunks
        moved |= edges_.reserve(edges_.used + totals[2] * 5 / 2);
    }
    // Neighbouring ranges go to the card in one call.
    struct Run {
        std::size_t to = 0, from = 0, count = 0;
    };
    const auto send = [](Pool& pool, const auto& data, Run& run) {
        if (run.count > 0) gl::NamedBufferSubData(pool.buffer, static_cast<GLintptr>(run.to * pool.item_size), static_cast<GLsizeiptr>(run.count * pool.item_size), data.data() + run.from);
        run.count = 0;
    };
    for (std::size_t b = 0; b < batches.size(); ++b) {
        const Batch& batch = batches[b];
        Run runs[3];
        Batch::Object at{};
        for (std::size_t i = 0; i < batch.objects.size(); ++i) {
            const Batch::Object& end = batch.objects[i];
            const std::uint32_t object = solids[b * batch_size + i];
            auto g = std::make_shared<Geometry>();
            const auto place = [&](Pool& pool, const auto& data, std::size_t from, std::size_t to, std::uint32_t Geometry::*first, std::uint32_t Geometry::*count, Run& run) {
                (*g).*count = static_cast<std::uint32_t>(to - from);
                const Geometry* old = geometry_[object].get();
                if (old && old->*count == (*g).*count) {
                    (*g).*first = old->*first;
                } else {
                    if (old) pool.give_back(old->*first, old->*count);
                    bool grown = false;
                    // Growing copies the buffer, so what waits must be in it first.
                    if (pool.used + (to - from) > pool.capacity) send(pool, data, run);
                    (*g).*first = pool.take((*g).*count, grown);
                    moved |= grown;
                }
                if (run.count > 0 && (run.to + run.count != (*g).*first || run.from + run.count != from)) send(pool, data, run);
                if (run.count == 0) run = {(*g).*first, from, 0};
                run.count += to - from;
            };
            place(vertices_, batch.vertices, at.vertices, end.vertices, &Geometry::vertex, &Geometry::vertices, runs[0]);
            place(indices_, batch.indices, at.indices, end.indices, &Geometry::index, &Geometry::indices, runs[1]);
            place(edges_, batch.edges, at.edges, end.edges, &Geometry::edge, &Geometry::edges, runs[2]);
            copy_indices(index_copy_, g->index, std::span(batch.indices).subspan(at.indices, end.indices - at.indices));
            copy_indices(edge_copy_, g->edge, std::span(batch.edges).subspan(at.edges, end.edges - at.edges));
            add_parts(*g, std::span(batch.parts).subspan(at.parts, end.parts - at.parts), *scene.objects()[object].primitive);
            geometry_[object] = std::move(g);
            owns_[object] = true;
            at = end;
        }
        send(vertices_, batch.vertices, runs[0]);
        send(indices_, batch.indices, runs[1]);
        send(edges_, batch.edges, runs[2]);
    }
    if (moved) attach_buffers();

    for (const std::uint32_t i : points) {
        const std::string& name = scene.objects()[i].model;
        const Model* model = scene.model(name);
        geometry_[i] = box_;
        if (!model || model->surfaces.empty()) continue;
        ModelGeometry& cached = models_[name];
        if (cached.source != model) {
            std::vector<MeshVertex> vertices;
            std::vector<std::uint32_t> indices, edges;
            auto g = std::make_shared<Geometry>();
            for (const Model::Surface& s : model->surfaces) {
                const auto base = static_cast<std::uint32_t>(vertices.size());
                g->parts.push_back({materials.find(s.shader), static_cast<std::uint32_t>(indices.size()), static_cast<std::uint32_t>(s.indices.size())});
                for (const Model::Vertex& v : s.vertices) {
                    MeshVertex out{};
                    std::copy(v.position.begin(), v.position.end(), out.position);
                    for (std::size_t k = 0; k < 3; ++k) out.normal[k] = static_cast<std::int16_t>(v.normal[k] * 32767);
                    std::copy(v.uv.begin(), v.uv.end(), out.uv);
                    vertices.push_back(out);
                }
                for (std::size_t k = 0; k < s.indices.size(); ++k) {
                    indices.push_back(base + s.indices[k]);
                    const std::uint32_t a = s.indices[k], c = s.indices[k % 3 == 2 ? k - 2 : k + 1];
                    if (a < c) edges.insert(edges.end(), {base + a, base + c});
                }
            }
            // An older version of the model stays until the next map, which is rare and small.
            upload(*g, vertices, indices, edges);
            for (Part& p : g->parts) p.first += g->index;
            cached = {std::move(g), model};
        }
        geometry_[i] = cached.geometry;
    }

    place_in_chunks(scene, solids);
    std::vector<std::uint32_t> sent;
    sent.reserve(changes.updated.size());
    for (const std::uint32_t i : changes.updated) {
        set_instance(i, scene);
        sent.push_back(instance_of(i));
    }
    for (const std::uint32_t i : selected_) {
        if (instance_of(i) < instances_.size()) instances_[instance_of(i)].flags = flag_selected;
    }
    // Close ones go in one call. Between far ones lies too much that did not change.
    std::sort(sent.begin(), sent.end());
    for (std::size_t from = 0; from < sent.size();) {
        std::size_t to = from + 1;
        while (to < sent.size() && sent[to] - sent[to - 1] <= 128) ++to;
        send_instances(sent[from], sent[to - 1] - sent[from] + 1);
        from = to;
    }
}

void MapRenderer::select(const std::vector<std::uint32_t>& objects) {
    const auto mark = [&](std::uint32_t flags) {
        for (const std::uint32_t i : selected_) {
            if (instance_of(i) >= instances_.size()) continue;
            instances_[instance_of(i)].flags = flags;
            
            if (selected_.size() <= 256) send_instances(instance_of(i), 1);
        }
        if (selected_.size() > 256) send_instances(0, static_cast<std::uint32_t>(instances_.size()));
    };
    // Nothing to join again for objects that stay selected.
    std::vector<std::uint32_t> before = selected_, after = objects, changed;
    std::sort(before.begin(), before.end());
    std::sort(after.begin(), after.end());
    std::set_symmetric_difference(before.begin(), before.end(), after.begin(), after.end(), std::back_inserter(changed));
    if (changed.empty()) return;
    mark(0);
    selected_ = objects;
    chunks_old_ = true;
    mark(flag_selected);
    for (const std::uint32_t i : changed) {
        if (i < chunk_of_.size() && chunk_of_[i] != none) chunks_[chunk_of_[i]].dirty = true;
    }
}

// ---- Chunks

void MapRenderer::touch(std::uint32_t object) {
    if (object >= chunk_of_.size() || chunk_of_[object] == none) return;
    // A selected object is in no picture of its chunk, so dragging it costs nothing here.
    if (instances_[instance_of(object)].flags != flag_selected) chunks_[chunk_of_[object]].dirty = true;
}

void MapRenderer::place_in_chunks(const Scene& scene, const std::vector<std::uint32_t>& objects) {
    std::vector<std::pair<std::uint64_t, std::uint32_t>> fresh;
    for (const std::uint32_t i : objects) {
        if (chunk_of_[i] == none) fresh.emplace_back(place_code(scene.objects()[i].bounds.center()), i);
        else touch(i);
    }
    std::sort(fresh.begin(), fresh.end());
    for (const auto& [code, i] : fresh) {
        if (chunks_.empty() || chunks_.back().members.size() >= chunk_size) chunks_.emplace_back();
        chunk_of_[i] = static_cast<std::uint32_t>(chunks_.size() - 1);
        chunks_.back().members.push_back(i);
        chunks_.back().dirty = true;
    }
}

void MapRenderer::build_chunk(Chunk& chunk, const Scene& scene) {
    pieces_.clear();
    joined_.clear();
    chunk.parts.clear();
    chunk.bounds = {};
    chunk.shown = 0;
    std::size_t edges = 0;
    for (const std::uint32_t i : chunk.members) {
        const Geometry* g = geometry_[i].get();
        if (!g || instances_[instance_of(i)].flags == flag_selected) continue;
        if (std::any_of(g->parts.begin(), g->parts.end(), [&](const Part& p) { return kinds_[p.material] == kind_blended; })) continue;
        for (const Part& p : g->parts) pieces_.push_back({g->vertex, p});
        chunk.bounds.add(scene.objects()[i].bounds);
        ++chunk.shown;
        edges += g->edges;
    }
    const auto send = [&](Pool& pool, std::uint32_t& first, std::uint32_t& room) {
        const auto count = static_cast<std::uint32_t>(joined_.size());
        if (count > room) {
            // Whole blocks, so that the space fits another chunk later.
            pool.give_back(first, room);
            room = (count + 4095) / 4096 * 4096;
            bool moved = false;
            first = pool.take(room, moved);
            if (moved) attach_buffers();
        }
        if (count > 0) gl::NamedBufferSubData(pool.buffer, static_cast<GLintptr>(first * sizeof(std::uint32_t)), static_cast<GLsizeiptr>(count * sizeof(std::uint32_t)), joined_.data());
    };
    std::sort(pieces_.begin(), pieces_.end(), [](const auto& a, const auto& b) { return a.second.material != b.second.material ? a.second.material < b.second.material : a.second.first < b.second.first; });
    for (const auto& [vertex, p] : pieces_) {
        if (chunk.parts.empty() || chunk.parts.back().material != p.material) chunk.parts.push_back({p.material, static_cast<std::uint32_t>(joined_.size()), 0});
        for (std::uint32_t k = 0; k < p.count; ++k) joined_.push_back(index_copy_[p.first + k] + vertex);
        chunk.parts.back().count += p.count;
    }
    send(indices_, chunk.index, chunk.index_room);
    for (Part& p : chunk.parts) p.first += chunk.index;

    joined_.clear();
    joined_.reserve(edges);
    for (const bool tools : {false, true}) {
        for (const std::uint32_t i : chunk.members) {
            const Geometry* g = geometry_[i].get();
            if (!g || instances_[instance_of(i)].flags == flag_selected) continue;
            bool only_tools = true, blended = false;
            for (const Part& p : g->parts) {
                only_tools &= kinds_[p.material] == kind_tool;
                blended |= kinds_[p.material] == kind_blended;
            }
            if (blended || only_tools != tools) continue;
            for (std::uint32_t k = 0; k < g->edges; ++k) joined_.push_back(edge_copy_[g->edge + k] + g->vertex);
        }
        (tools ? chunk.tool_edges : chunk.edges) = static_cast<std::uint32_t>(joined_.size());
    }
    chunk.tool_edges -= chunk.edges;
    send(edges_, chunk.edge, chunk.edge_room);
    chunk.dirty = false;
}

// Brings all chunks up to date. Does nothing on most frames.
void MapRenderer::build_chunks(const Scene& scene, const Materials& materials) {
    bool other_kinds = kinds_.size() != materials.size();
    kinds_.resize(materials.size(), kind_solid);
    for (MaterialId m = 0; m < materials.size(); ++m) {
        const Kind kind = (materials[m].hidden_side ? kind_tool : kind_of(materials[m].surface));
        other_kinds |= kinds_[m] != kind;
        kinds_[m] = kind;
    }
    if (!other_kinds && !chunks_old_) return;
    SPLINE_ZONE("MapRenderer::build_chunks");
    if (other_kinds) {
        for (Chunk& chunk : chunks_) chunk.dirty = true;
        std::fill(traits_.begin(), traits_.end(), std::uint8_t{0});
    }
    for (Chunk& chunk : chunks_) {
        if (chunk.dirty) build_chunk(chunk, scene);
    }
    loose_.clear();
    lights_.clear();
    for (std::uint32_t i = 0; i < geometry_.size(); ++i) {
        std::uint8_t& traits = traits_[i];
        if (!traits) {
            traits = trait_known;
            if (const Geometry* g = geometry_[i].get()) {
                traits |= trait_shown;
                if (scene.objects()[i].light > 0) traits |= trait_light;
                if (std::any_of(g->parts.begin(), g->parts.end(), [&](const Part& p) { return kinds_[p.material] == kind_blended; })) traits |= trait_blended;
            }
        }
        if (!(traits & trait_shown)) continue;
        if (traits & trait_light) lights_.push_back(i);
        if (chunk_of_[i] == none || traits & trait_blended) loose_.push_back(i);
    }
    for (const std::uint32_t i : selected_) {
        if (i < traits_.size() && traits_[i] & trait_shown && chunk_of_[i] != none && !(traits_[i] & trait_blended)) loose_.push_back(i);
    }
    chunks_old_ = false;
}

// ---- Drawing

void MapRenderer::set_overlay(std::span<const OverlayLine> lines) {
    overlay_lines_ = lines.size();
    if (lines.empty()) return;
    if (overlay_buffer_ == 0) gl::CreateBuffers(1, &overlay_buffer_);
    if (lines.size() > overlay_room_) overlay_room_ = lines.size() + lines.size() / 2;
    // A new store, because the card may still read the old one.
    gl::NamedBufferData(overlay_buffer_, static_cast<GLsizeiptr>(overlay_room_ * sizeof(OverlayLine)), nullptr, GL_DYNAMIC_DRAW);
    gl::NamedBufferSubData(overlay_buffer_, 0, static_cast<GLsizeiptr>(lines.size_bytes()), lines.data());
}

void MapRenderer::set_compiled(const BspMap* map) {
    if (compiled_array_) gl::DeleteVertexArrays(1, &compiled_array_);
    for (GLuint* buffer : {&compiled_vertices_, &compiled_indices_, &compiled_sorted_}) {
        if (*buffer) gl::DeleteBuffers(1, buffer);
        *buffer = 0;
    }
    if (compiled_lights_) gl::DeleteTextures(1, &compiled_lights_);
    compiled_array_ = compiled_lights_ = 0;
    compiled_count_ = 0;
    compiled_parts_.clear();
    props_.clear();
    if (!map || map->vertices.empty()) return;
    gl::CreateBuffers(1, &compiled_vertices_);
    gl::NamedBufferData(compiled_vertices_, static_cast<GLsizeiptr>(map->vertices.size() * sizeof(BspVertex)), map->vertices.data(), GL_STATIC_DRAW);
    gl::CreateBuffers(1, &compiled_indices_);
    gl::CreateVertexArrays(1, &compiled_array_);
    gl::VertexArrayVertexBuffer(compiled_array_, 0, compiled_vertices_, 0, sizeof(BspVertex));
    gl::VertexArrayElementBuffer(compiled_array_, compiled_indices_);
    const auto attribute = [&](GLuint at, GLint size, GLenum type, bool whole, std::size_t offset) {
        gl::EnableVertexArrayAttrib(compiled_array_, at);
        gl::VertexArrayAttribFormat(compiled_array_, at, size, type, whole, static_cast<GLuint>(offset));
        gl::VertexArrayAttribBinding(compiled_array_, at, 0);
    };
    attribute(0, 3, GL_FLOAT, false, offsetof(BspVertex, position));
    attribute(1, 3, GL_FLOAT, false, offsetof(BspVertex, light));
    attribute(2, 4, GL_UNSIGNED_BYTE, true, offsetof(BspVertex, color));
    attribute(3, 2, GL_FLOAT, false, offsetof(BspVertex, st));
    if (map->light_count > 0) {
        constexpr int side = BspMap::light_size;
        gl::CreateTextures(GL_TEXTURE_2D_ARRAY, 1, &compiled_lights_);
        gl::TextureStorage3D(compiled_lights_, 1, GL_RGBA8, side, side, map->light_count);
        std::vector<std::uint8_t> rgba(static_cast<std::size_t>(side * side) * 4, 255);
        for (int layer = 0; layer < map->light_count; ++layer) {
            const std::uint8_t* from = map->lights.data() + static_cast<std::size_t>(layer) * side * side * 3;
            for (std::size_t i = 0; i < rgba.size() / 4; ++i) std::copy_n(from + i * 3, 3, rgba.data() + i * 4);
            gl::TextureSubImage3D(compiled_lights_, 0, 0, 0, layer, side, side, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        }
        gl::TextureParameteri(compiled_lights_, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl::TextureParameteri(compiled_lights_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl::TextureParameteri(compiled_lights_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl::TextureParameteri(compiled_lights_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    show_compiled(map->visible_indices(-1));
}

void MapRenderer::set_compiled_parts(std::span<const std::uint32_t> indices, std::vector<CompiledPart> parts) {
    compiled_parts_.clear();
    if (!compiled_array_ || indices.empty()) return;
    if (!compiled_sorted_) gl::CreateBuffers(1, &compiled_sorted_);
    gl::NamedBufferData(compiled_sorted_, static_cast<GLsizeiptr>(indices.size_bytes()), indices.data(), GL_STATIC_DRAW);
    compiled_parts_ = std::move(parts);
}

void MapRenderer::show_compiled(std::span<const std::uint32_t> indices) {
    if (!compiled_array_) return;
    compiled_count_ = indices.size();
    if (!indices.empty()) gl::NamedBufferData(compiled_indices_, static_cast<GLsizeiptr>(indices.size_bytes()), indices.data(), GL_DYNAMIC_DRAW);
}

void MapRenderer::begin_frame() {
    ring_part_ = (ring_part_ + 1) % ring_parts;
    ring_used_ = 0;
    if (GLsync& fence = fences_[ring_part_]) {
        while (gl::ClientWaitSync(fence, GL_SYNC_FLUSH_COMMANDS_BIT, 100'000'000) == GL_TIMEOUT_EXPIRED) {}
        gl::DeleteSync(fence);
        fence = nullptr;
    }
    stats_old_ = true;
}

void MapRenderer::end_frame() {
    if (fences_[ring_part_]) gl::DeleteSync(fences_[ring_part_]);
    fences_[ring_part_] = gl::FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
}

std::byte* MapRenderer::take_commands(std::size_t bytes, std::size_t& offset) {
    if (ring_used_ + bytes > ring_size_) {
        // Rare: the map grew. Commands that are already issued keep the old
        // buffer alive in the driver.
        if (command_buffer_) gl::DeleteBuffers(1, &command_buffer_);
        ring_size_ = std::max<std::size_t>((ring_used_ + bytes) * 2, 1 << 20);
        gl::CreateBuffers(1, &command_buffer_);
        constexpr GLbitfield access = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
        gl::NamedBufferStorage(command_buffer_, static_cast<GLsizeiptr>(ring_size_ * ring_parts), nullptr, access);
        commands_ = static_cast<std::byte*>(gl::MapNamedBufferRange(command_buffer_, 0, static_cast<GLsizeiptr>(ring_size_ * ring_parts), access));
        ring_used_ = 0;
        for (GLsync& fence : fences_) {
            if (fence) gl::DeleteSync(fence);
            fence = nullptr;
        }
    }
    offset = ring_part_ * ring_size_ + ring_used_;
    ring_used_ += (bytes + 63) / 64 * 64;
    return commands_ + offset;
}

void MapRenderer::use_material(const Materials::Material& m, const DrawOptions& options) {
    const Surface& s = m.surface;
    const GLuint id = surface_.id;
    const auto place = [&](const char* name) { return surface_.at(name); };
    const int kind = s.fog ? 3 : s.sky ? (m.sky_box ? 2 : 1) : m.plain ? 4 : 0;
    gl::ProgramUniform1i(id, place("kind"), kind);
    gl::ProgramUniform2f(id, place("texture_size"), static_cast<float>(m.width), static_cast<float>(m.height));
    const double t = options.seconds;
    const auto wrap = [](double v) { return static_cast<float>(v - std::floor(v)); };
    gl::ProgramUniform4f(id, place("motion"), static_cast<float>(s.motion.scale[0]), static_cast<float>(s.motion.scale[1]), wrap(s.motion.scroll[0] * t), wrap(s.motion.scroll[1] * t));
    gl::ProgramUniform1f(id, place("turn"), static_cast<float>(std::fmod(-s.motion.rotate * t, 360) * std::numbers::pi / 180));
    gl::ProgramUniform1f(id, place("sky_time"), wrap(s.motion.scroll[0] * t));
    const auto opacity = static_cast<float>(s.opacity);
    if (s.fog) gl::ProgramUniform4f(id, place("base_color"), static_cast<float>(s.fog_color[0]), static_cast<float>(s.fog_color[1]), static_cast<float>(s.fog_color[2]), 1);
    else gl::ProgramUniform4f(id, place("base_color"), m.color[0], m.color[1], m.color[2], opacity);
    gl::ProgramUniform2f(id, place("alpha_test"), static_cast<float>(s.alpha_above), s.alpha_above < 0 ? 0.0f : s.alpha_below ? -1.0f : 1.0f);
    gl::BindTextureUnit(0, m.texture);
    if (m.sky_box) gl::BindTextureUnit(1, m.sky_box);
    if (s.two_sided || s.opacity < 1) gl::Disable(GL_CULL_FACE);
    else gl::Enable(GL_CULL_FACE);
    ++stats_.batches;
}

void MapRenderer::collect_lights(const Scene& scene, const View& view) {
    near_lights_.clear();
    const Vec3 from = view.kind == ViewKind::perspective ? view.eye + view.forward * 256 : view.center;
    for (const std::uint32_t i : lights_) {
        const SceneObject& o = scene.objects()[i];
        // Bright lights matter further away.
        near_lights_.emplace_back(length(o.transform.origin - from) - o.light / o.light_fade, i);
    }
    const std::size_t count = std::min(near_lights_.size(), max_lights);
    std::partial_sort(near_lights_.begin(), near_lights_.begin() + static_cast<std::ptrdiff_t>(count), near_lights_.end());
    float data[max_lights * 2][4] = {};
    for (std::size_t i = 0; i < count; ++i) {
        const SceneObject& o = scene.objects()[near_lights_[i].second];
        for (int k = 0; k < 3; ++k) {
            data[i][k] = static_cast<float>(o.transform.origin[k]);
            data[max_lights + i][k] = o.color[static_cast<std::size_t>(k)];
        }
        data[i][3] = static_cast<float>(o.light);
        data[max_lights + i][3] = o.light_squared ? 0.0f : static_cast<float>(o.light_fade);
    }
    gl::NamedBufferSubData(light_buffer_, 0, sizeof data, data);
    gl::BindBufferBase(GL_UNIFORM_BUFFER, 0, light_buffer_);
    gl::ProgramUniform1i(surface_.id, surface_.at("light_count"), static_cast<GLint>(count));
}

void MapRenderer::set_blend(BlendMode mode) {
    switch (mode) {
    case BlendMode::add: gl::BlendFunc(GL_ONE, GL_ONE); break;
    case BlendMode::filter: gl::BlendFunc(GL_ZERO, GL_SRC_COLOR); break;
    default: gl::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); break;
    }
}

// Nothing here that only the editor has: no markers, no tool surfaces.
void MapRenderer::draw_game(const Scene& scene, const View& view, const DrawOptions& options, const Materials& materials) {
    if (!compiled_array_) return;
    const GLuint id = game_.id;
    const auto place = [&](const char* name) { return game_.at(name); };
    const auto wrap = [](double v) { return static_cast<float>(v - std::floor(v)); };
    gl::ProgramUniformMatrix4fv(id, place("to_clip"), 1, GL_FALSE, view.matrix.data());
    gl::ProgramUniform3f(id, place("eye"), static_cast<float>(view.eye.x), static_cast<float>(view.eye.y), static_cast<float>(view.eye.z));
    enum Kind { whole, second, glassy };
    const auto pass = [&](Kind wanted) {
        gl::UseProgram(id);
        gl::BindVertexArray(compiled_array_);
        gl::VertexArrayElementBuffer(compiled_array_, compiled_sorted_);
        gl::CullFace(GL_FRONT); // the game winds its triangles the other way
        if (compiled_lights_) gl::BindTextureUnit(2, compiled_lights_);
        for (const CompiledPart& part : compiled_parts_) {
            const Materials::Material& m = materials[part.material];
            const Surface& s = m.surface;
            const bool blended = !s.sky && (s.blend != BlendMode::none || s.opacity < 1);
            if (s.tool || s.fog || (s.sky && !options.sky) || wanted != (part.over ? second : blended ? glassy : whole)) continue;
            const double t = options.seconds;
            gl::ProgramUniform1i(id, place("kind"), s.sky ? (m.sky_box ? 2 : 1) : s.self_lit ? 5 : 0);
            gl::ProgramUniform1i(id, place("over"), part.over);
            gl::ProgramUniform1f(id, place("opacity"), static_cast<float>(s.opacity));
            gl::ProgramUniform4f(id, place("motion"), static_cast<float>(s.motion.scale[0]), static_cast<float>(s.motion.scale[1]), wrap(s.motion.scroll[0] * t), wrap(s.motion.scroll[1] * t));
            gl::ProgramUniform1f(id, place("turn"), static_cast<float>(std::fmod(-s.motion.rotate * t, 360) * std::numbers::pi / 180));
            gl::ProgramUniform1f(id, place("clouds"), static_cast<float>(s.cloud_height));
            gl::ProgramUniform2f(id, place("alpha_test"), static_cast<float>(s.alpha_above), s.alpha_above < 0 ? 0.0f : s.alpha_below ? -1.0f : 1.0f);
            gl::BindTextureUnit(0, m.texture);
            if (m.sky_box) gl::BindTextureUnit(1, m.sky_box);
            if (s.two_sided || blended) gl::Disable(GL_CULL_FACE);
            else gl::Enable(GL_CULL_FACE);
            if (wanted == glassy) set_blend(s.blend);
            gl::DrawElements(GL_TRIANGLES, static_cast<GLsizei>(part.count), GL_UNSIGNED_INT, reinterpret_cast<const void*>(static_cast<std::size_t>(part.first) * sizeof(std::uint32_t)));
            stats_.triangles += part.count / 3;
            ++stats_.draws, ++stats_.batches;
        }
        gl::VertexArrayElementBuffer(compiled_array_, compiled_indices_);
        gl::CullFace(GL_BACK);
    };
    pass(whole);
    gl::Enable(GL_BLEND);
    gl::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    gl::DepthMask(GL_FALSE);
    pass(second);
    gl::DepthMask(GL_TRUE);
    gl::Disable(GL_BLEND);

    // Models that are not part of the compiled map.
    std::size_t count = 0;
    const auto geometry_of = [&](const Prop& p) { return p.object < geometry_.size() && geometry_[p.object] != box_ ? geometry_[p.object].get() : nullptr; };
    for (const Prop& p : props_) count += geometry_of(p) ? geometry_of(p)->parts.size() : 0;
    if (count > 0) {
        std::size_t offset = 0, n = 0;
        auto* commands = reinterpret_cast<DrawCommand*>(take_commands(count * sizeof(DrawCommand), offset));
        gl::BindBuffer(GL_DRAW_INDIRECT_BUFFER, command_buffer_);
        gl::BindVertexArray(surfaces_array_);
        gl::UseProgram(surface_.id);
        gl::ProgramUniformMatrix4fv(surface_.id, surface_.at("to_clip"), 1, GL_FALSE, view.matrix.data());
        gl::ProgramUniform3f(surface_.id, surface_.at("eye"), static_cast<float>(view.eye.x), static_cast<float>(view.eye.y), static_cast<float>(view.eye.z));
        gl::ProgramUniform1i(surface_.id, surface_.at("mode"), 0);
        for (const Prop& p : props_) {
            const Geometry* g = geometry_of(p);
            if (!g || outside(view.frustum, scene.objects()[p.object].bounds)) continue;
            gl::ProgramUniform1f(surface_.id, surface_.at("brightness"), p.light);
            for (const Part& part : g->parts) {
                const Surface& s = materials[part.material].surface;
                if (s.tool || s.sky || s.fog) continue;
                commands[n] = {part.count, 1, part.first, static_cast<std::int32_t>(g->vertex), instance_of(p.object)};
                use_material(materials[part.material], options);
                if (s.blend != BlendMode::none) gl::Enable(GL_BLEND), set_blend(s.blend);
                gl::MultiDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT, reinterpret_cast<const void*>(offset + n++ * sizeof(DrawCommand)), 1, sizeof(DrawCommand));
                gl::Disable(GL_BLEND);
            }
        }
    }
    gl::Enable(GL_BLEND);
    gl::DepthMask(GL_FALSE);
    pass(glassy);
    gl::DepthMask(GL_TRUE);
    gl::Disable(GL_BLEND);
    gl::Disable(GL_CULL_FACE);
}

void MapRenderer::draw(const Scene& scene, const View& view, const DrawOptions& options, const Materials& materials, ViewTarget& target) {
    SPLINE_ZONE("MapRenderer::draw");
    // The numbers stay when a frame needs no new picture.
    if (stats_old_) stats_ = {};
    stats_old_ = false;
    build_chunks(scene, materials);
    target.begin(options.background);
    gl::ClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
    gl::Enable(GL_DEPTH_TEST);
    gl::DepthFunc(GL_GEQUAL);
    gl::CullFace(GL_BACK);
    gl::Disable(GL_BLEND);
    gl::Disable(0x0C11); // GL_SCISSOR_TEST, which the user interface leaves on
    const bool flat = view.kind != ViewKind::perspective;
    const bool lines_only = options.mode == DrawMode::wireframe;
    const bool no_surfaces = lines_only || options.mode == DrawMode::lightmap || options.mode == DrawMode::game;

    const auto draw_grid = [&] {
        gl::UseProgram(grid_.id);
        const auto vector = [&](const char* name, Vec3 v) { gl::ProgramUniform3f(grid_.id, grid_.at(name), static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)); };
        const double half_y = flat ? view.scale * view.height / 2 : view.scale, half_x = half_y * view.width / view.height;
        vector("eye", flat ? view.center : view.eye);
        vector("ahead", view.forward);
        vector("across", view.right * half_x);
        vector("above", view.up * half_y);
        vector("line_color", flat ? Vec3{0.42, 0.45, 0.5} : Vec3{0.5, 0.53, 0.58});
        gl::ProgramUniform1i(grid_.id, grid_.at("axis"), view.kind == ViewKind::front ? 1 : view.kind == ViewKind::side ? 0 : 2);
        gl::ProgramUniform1i(grid_.id, grid_.at("flat_view"), flat);
        gl::ProgramUniform1f(grid_.id, grid_.at("spacing"), static_cast<float>(options.grid_size));
        gl::BindVertexArray(empty_array_);
        gl::Enable(GL_BLEND);
        gl::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        gl::DepthMask(GL_FALSE);
        gl::DrawArrays(GL_TRIANGLES, 0, 3);
        gl::DepthMask(GL_TRUE);
        gl::Disable(GL_BLEND);
        ++stats_.batches;
    };
    if (options.grid && flat) draw_grid();

    visible_.clear();
    for (const std::uint32_t i : loose_) {
        if (!outside(view.frustum, scene.objects()[i].bounds)) visible_.push_back(i);
    }
    visible_chunks_.clear();
    for (std::uint32_t i = 0; i < chunks_.size(); ++i) {
        if (!outside(view.frustum, chunks_[i].bounds)) visible_chunks_.push_back(i);
    }

    // Which pass each material belongs to.
    passes_.resize(materials.size());
    counts_.assign(materials.size(), 0);
    starts_.resize(materials.size());
    for (MaterialId m = 0; m < materials.size(); ++m) {
        const Surface& s = materials[m].surface;
        const bool blended = s.opacity < 1 || s.blend != BlendMode::none || s.fog;
        const bool inside = options.look_inside && options.mode != DrawMode::overdraw && materials[m].hidden_side;
        passes_[m] = (s.tool && !options.tool_surfaces) || (s.sky && !options.sky) || inside ? hidden : options.mode == DrawMode::overdraw ? solid : s.sky ? sky : blended ? see_through : solid;
    }

    std::size_t kept = 0, total = 0, lines = 0;
    for (const std::uint32_t i : visible_chunks_) {
        const Chunk& chunk = chunks_[i];
        stats_.objects += chunk.shown;
        if (chunk.edges + chunk.tool_edges > 0) ++lines;
        if (no_surfaces) continue;
        for (const Part& p : chunk.parts) {
            if (passes_[p.material] == hidden) continue;
            ++stats_.draws;
            stats_.triangles += p.count / 3;
            ++counts_[p.material];
            ++total;
        }
    }
    see_through_.clear();
    for (const std::uint32_t i : visible_) {
        const Geometry* g = geometry_[i].get();
        if (!g || (!options.entities && !scene.objects()[i].primitive)) continue;
        bool shown = false;
        for (const Part& p : g->parts) {
            const std::uint8_t pass = passes_[p.material];
            if (pass == hidden) continue;
            shown = true;
            if (no_surfaces) continue;
            ++stats_.draws;
            stats_.triangles += p.count / 3;
            if (pass == see_through) {
                const double distance = dot(scene.objects()[i].bounds.center() - view.eye, view.forward);
                see_through_.push_back({distance, p.material, {p.count, 1, p.first, static_cast<std::int32_t>(g->vertex), instance_of(i)}});
            } else {
                ++counts_[p.material];
                ++total;
            }
        }
        if (!shown) continue;
        visible_[kept++] = i;
        if (g->edges > 0) ++lines;
    }
    visible_.resize(kept);
    stats_.objects += kept;

    const auto matrix = [&](const Program& program) { gl::ProgramUniformMatrix4fv(program.id, program.at("to_clip"), 1, GL_FALSE, view.matrix.data()); };
    std::size_t offset = 0;
    if (options.mode == DrawMode::game) draw_game(scene, view, options, materials);
    if (options.mode == DrawMode::lightmap && compiled_count_ > 0) {
        gl::Enable(GL_CULL_FACE);
        gl::CullFace(GL_FRONT); // the game winds its triangles the other way
        gl::UseProgram(compiled_.id);
        matrix(compiled_);
        gl::BindTextureUnit(0, compiled_lights_);
        gl::BindVertexArray(compiled_array_);
        gl::DrawElements(GL_TRIANGLES, static_cast<GLsizei>(compiled_count_), GL_UNSIGNED_INT, nullptr);
        gl::Disable(GL_CULL_FACE);
        gl::CullFace(GL_BACK);
        stats_.triangles += compiled_count_ / 3;
        ++stats_.draws, ++stats_.batches;
    }
    if (!no_surfaces && total + see_through_.size() > 0) {
        auto* commands = reinterpret_cast<DrawCommand*>(take_commands((total + see_through_.size()) * sizeof(DrawCommand), offset));
        std::uint32_t at = 0;
        for (MaterialId m = 0; m < materials.size(); ++m) {
            starts_[m] = at;
            at += counts_[m];
        }
        for (const std::uint32_t i : visible_chunks_) {
            for (const Part& p : chunks_[i].parts) {
                if (passes_[p.material] != hidden) commands[starts_[p.material]++] = {p.count, 1, p.first, 0, 0};
            }
        }
        for (const std::uint32_t i : visible_) {
            const Geometry& g = *geometry_[i];
            for (const Part& p : g.parts) {
                if (passes_[p.material] == solid || passes_[p.material] == sky) commands[starts_[p.material]++] = {p.count, 1, p.first, static_cast<std::int32_t>(g.vertex), instance_of(i)};
            }
        }
        std::sort(see_through_.begin(), see_through_.end(), [](const SeeThrough& a, const SeeThrough& b) { return a.distance != b.distance ? a.distance > b.distance : a.command.instance < b.command.instance; });
        for (std::size_t i = 0; i < see_through_.size(); ++i) commands[total + i] = see_through_[i].command;

        gl::BindBuffer(GL_DRAW_INDIRECT_BUFFER, command_buffer_);
        gl::BindVertexArray(surfaces_array_);
        gl::UseProgram(surface_.id);
        matrix(surface_);
        gl::ProgramUniform3f(surface_.id, surface_.at("eye"), static_cast<float>(view.eye.x), static_cast<float>(view.eye.y), static_cast<float>(view.eye.z));
        gl::ProgramUniform1i(surface_.id, surface_.at("mode"), options.mode == DrawMode::lit ? 1 : options.mode == DrawMode::flat ? 2 : options.mode == DrawMode::overdraw ? 3 : 0);
        gl::ProgramUniform1f(surface_.id, surface_.at("brightness"), static_cast<float>(options.brightness));
        if (options.mode == DrawMode::lit) collect_lights(scene, view);
        const auto run = [&](std::size_t first, std::size_t count) {
            gl::MultiDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT, reinterpret_cast<const void*>(offset + first * sizeof(DrawCommand)), static_cast<GLsizei>(count), sizeof(DrawCommand));
        };
        if (options.mode == DrawMode::overdraw) {
            gl::Disable(GL_DEPTH_TEST);
            gl::Enable(GL_BLEND);
            gl::BlendFunc(GL_ONE, GL_ONE);
        }
        for (MaterialId m = 0; m < materials.size(); ++m) {
            if (counts_[m] == 0) continue;
            use_material(materials[m], options);
            run(starts_[m] - counts_[m], counts_[m]);
        }
        if (options.mode == DrawMode::overdraw) {
            gl::Enable(GL_DEPTH_TEST);
            gl::Disable(GL_BLEND);
        }
        if (options.grid && !flat) draw_grid();
        if (!see_through_.empty()) {
            gl::BindVertexArray(surfaces_array_);
            gl::UseProgram(surface_.id);
            gl::Enable(GL_BLEND);
            gl::DepthMask(GL_FALSE);
            for (std::size_t i = 0; i < see_through_.size();) {
                std::size_t end = i + 1;
                while (end < see_through_.size() && see_through_[end].material == see_through_[i].material) ++end;
                const Materials::Material& m = materials[see_through_[i].material];
                use_material(m, options);
                set_blend(options.mode == DrawMode::flat ? BlendMode::alpha : m.surface.blend);
                run(total + i, end - i);
                i = end;
            }
            gl::DepthMask(GL_TRUE);
            gl::Disable(GL_BLEND);
        }
    } else if (options.grid && !flat) {
        draw_grid();
    }
    gl::Disable(GL_CULL_FACE);

    // Objects without any other surface would be gone.
    if (options.look_inside && options.tool_surfaces && !lines_only && !options.edges && lines > 0) {
        auto* commands = reinterpret_cast<DrawCommand*>(take_commands(lines * sizeof(DrawCommand), offset));
        std::size_t n = 0;
        for (const std::uint32_t i : visible_chunks_) {
            const Chunk& chunk = chunks_[i];
            if (chunk.tool_edges > 0) commands[n++] = {chunk.tool_edges, 1, chunk.edge + chunk.edges, 0, 0};
        }
        if (n > 0) {
            gl::BindBuffer(GL_DRAW_INDIRECT_BUFFER, command_buffer_);
            gl::BindVertexArray(lines_array_);
            gl::UseProgram(line_.id);
            matrix(line_);
            gl::ProgramUniform2f(line_.id, line_.at("pull"), 1.001f, 0.0f);
            gl::ProgramUniform4f(line_.id, line_.at("base_color"), 0.62f, 0.5f, 0.72f, 0.7f);
            gl::Enable(GL_BLEND);
            gl::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            gl::MultiDrawElementsIndirect(GL_LINES, GL_UNSIGNED_INT, reinterpret_cast<const void*>(offset), static_cast<GLsizei>(n), 0);
            gl::Disable(GL_BLEND);
            ++stats_.batches;
        }
    }

    if ((lines_only || options.edges) && lines > 0) {
        auto* commands = reinterpret_cast<DrawCommand*>(take_commands(lines * sizeof(DrawCommand), offset));
        std::size_t n = 0;
        for (const std::uint32_t i : visible_chunks_) {
            const Chunk& chunk = chunks_[i];
            const std::uint32_t count = chunk.edges + (options.tool_surfaces ? chunk.tool_edges : 0);
            if (count > 0) commands[n++] = {count, 1, chunk.edge, 0, 0};
        }
        for (const std::uint32_t i : visible_) {
            const Geometry& g = *geometry_[i];
            if (g.edges > 0) commands[n++] = {g.edges, 1, g.edge, static_cast<std::int32_t>(g.vertex), instance_of(i)};
        }
        gl::BindBuffer(GL_DRAW_INDIRECT_BUFFER, command_buffer_);
        gl::BindVertexArray(lines_array_);
        gl::UseProgram(line_.id);
        matrix(line_);
        gl::ProgramUniform2f(line_.id, line_.at("pull"), 1.001f, flat ? 1e-5f : 0.0f);
        const float bright = lines_only ? 0.72f : 0.08f;
        gl::ProgramUniform4f(line_.id, line_.at("base_color"), bright, bright, bright, lines_only ? 1.0f : 0.6f);
        gl::Enable(GL_BLEND);
        gl::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        gl::MultiDrawElementsIndirect(GL_LINES, GL_UNSIGNED_INT, reinterpret_cast<const void*>(offset), static_cast<GLsizei>(n), 0);
        gl::Disable(GL_BLEND);
        ++stats_.batches;
        if (lines_only) stats_.draws += n;
    }

    if (!selected_.empty()) {
        auto* commands = reinterpret_cast<LineCommand*>(take_commands(selected_.size() * sizeof(LineCommand), offset));
        std::size_t n = 0;
        for (const std::uint32_t i : selected_) {
            if (i >= geometry_.size() || !geometry_[i] || geometry_[i]->edges == 0) continue;
            const Geometry& g = *geometry_[i];
            commands[n++] = {g.edges * 3, 1, g.edge * 3, instance_of(i)};
        }
        gl::BindBuffer(GL_DRAW_INDIRECT_BUFFER, command_buffer_);
        gl::BindVertexArray(lines_array_);
        gl::BindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, vertices_.buffer);
        gl::BindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, edges_.buffer);
        gl::UseProgram(outline_.id);
        matrix(outline_);
        gl::ProgramUniform2f(outline_.id, outline_.at("screen"), static_cast<float>(view.width), static_cast<float>(view.height));
        gl::ProgramUniform2f(outline_.id, outline_.at("pull"), 1.002f, flat ? 2e-5f : 0.0f);
        gl::Enable(GL_BLEND);
        gl::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        gl::DepthMask(GL_FALSE);
        // First faint and through everything, then strong where it can be seen.
        for (const bool visible : {false, true}) {
            if (visible) gl::Enable(GL_DEPTH_TEST);
            else gl::Disable(GL_DEPTH_TEST);
            gl::ProgramUniform1f(outline_.id, outline_.at("width"), visible ? 2.0f : 1.0f);
            gl::ProgramUniform4f(outline_.id, outline_.at("base_color"), 1.0f, 0.62f, 0.2f, visible ? 1.0f : 0.4f);
            gl::MultiDrawArraysIndirect(GL_TRIANGLES, reinterpret_cast<const void*>(offset), static_cast<GLsizei>(n), 0);
            ++stats_.batches;
        }
        gl::DepthMask(GL_TRUE);
        gl::Disable(GL_BLEND);
    }
    if (options.overlay && overlay_lines_ > 0) {
        gl::BindVertexArray(empty_array_);
        gl::BindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, overlay_buffer_);
        gl::UseProgram(overlay_.id);
        matrix(overlay_);
        gl::ProgramUniform2f(overlay_.id, overlay_.at("screen"), static_cast<float>(view.width), static_cast<float>(view.height));
        gl::Enable(GL_BLEND);
        gl::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        gl::DepthMask(GL_FALSE);
        // Also faintly behind walls, as the outlines above. Flat views have no behind.
        for (const bool visible : {false, true}) {
            if (flat && visible) break;
            if (visible) gl::Enable(GL_DEPTH_TEST);
            else gl::Disable(GL_DEPTH_TEST);
            gl::ProgramUniform1f(overlay_.id, overlay_.at("strength"), visible || flat ? 0.9f : 0.18f);
            gl::DrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(overlay_lines_ * 6));
            ++stats_.batches;
        }
        gl::DepthMask(GL_TRUE);
        gl::Disable(GL_BLEND);
    }
    gl::Disable(GL_DEPTH_TEST);
    gl::BindVertexArray(0);
    gl::UseProgram(0);
    // The user interface expects the usual depth range.
    gl::ClipControl(GL_LOWER_LEFT, GL_NEGATIVE_ONE_TO_ONE);
    target.finish();
}

} // namespace spline
