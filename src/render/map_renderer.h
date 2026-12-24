#pragma once
// Draws a scene. Geometry stays on the graphics card, and only objects that
// changed are sent again. Each picture is a list of draw commands that is
// filled once per material.
#include "map/bsp.h"
#include "map/mesh.h"
#include "map/scene.h"
#include "render/camera.h"
#include "render/materials.h"

#include <map>
#include <memory>
#include <span>

namespace spline {

enum class DrawMode { textured, lit, wireframe, flat, overdraw, lightmap, game };

struct DrawOptions {
    DrawMode mode = DrawMode::textured;
    bool edges = false;         // thin lines on top of the surfaces
    bool grid = true;
    double grid_size = 8;
    bool tool_surfaces = true;  // caulk, clip and others the game does not draw
    bool look_inside = false;   // caulk only as lines, so that one sees into rooms from outside
    bool entities = true;       // models and boxes
    bool sky = true;            // false looks through it, for a picture from above
    bool overlay = false;       // the lines from set_overlay
    double seconds = 0;         // for moving textures
    double brightness = 1;      // of the 3D view
    std::array<float, 3> background{0.12f, 0.13f, 0.15f};
};

// A line over the map, with a colour (0xAABBGGRR) at each end.
struct OverlayLine {
    float a[3];
    std::uint32_t color_a;
    float b[3];
    std::uint32_t color_b;
};

struct DrawStats {
    std::size_t objects = 0, draws = 0, triangles = 0, batches = 0;
};

// A picture to draw into, with smooth edges.
class ViewTarget {
public:
    ViewTarget() = default;
    ~ViewTarget() { release(); }
    ViewTarget(const ViewTarget&) = delete;
    ViewTarget& operator=(const ViewTarget&) = delete;

    bool resize(int width, int height); // true when it changed
    void begin(const std::array<float, 3>& background);
    void finish(); // the texture is complete after this
    GLuint texture() const { return texture_; }
    int width() const { return width_; }
    int height() const { return height_; }
    Image read() const; // slow, for screenshots

private:
    void release();
    int width_ = 0, height_ = 0;
    GLuint framebuffer_ = 0, color_ = 0, depth_ = 0, resolve_ = 0, texture_ = 0;
};

class MapRenderer {
public:
    static Result<std::unique_ptr<MapRenderer>> create();
    ~MapRenderer();
    MapRenderer(const MapRenderer&) = delete;
    MapRenderer& operator=(const MapRenderer&) = delete;

    void clear(); // before another scene
    void update(const Scene& scene, const Scene::Changes& changes, const ShaderTable& shaders, Materials& materials, JobSystem& jobs);
    void select(const std::vector<std::uint32_t>& objects); // replaces the selection

    void set_overlay(std::span<const OverlayLine> lines);
    void set_compiled(const BspMap* map); // what DrawMode::lightmap shows, copied to the card
    // For DrawMode::game: which triangles of it have which material, and which models of the scene stand in it.
    struct CompiledPart {
        MaterialId material = 0;
        std::uint32_t first = 0, count = 0;
        bool over = false; // a second picture, as strong as the alpha of the corners
    };
    struct Prop {
        std::uint32_t object = 0;
        float light = 1;
    };
    void set_compiled_parts(std::span<const std::uint32_t> indices, std::vector<CompiledPart> parts);
    void set_props(std::vector<Prop> props) { props_ = std::move(props); }
    void show_compiled(std::span<const std::uint32_t> indices); // only these of it
    void begin_frame(); // once, before the pictures of a frame
    void draw(const Scene& scene, const View& view, const DrawOptions& options, const Materials& materials, ViewTarget& target);
    void end_frame();
    const DrawStats& stats() const { return stats_; }

private:
    // Hands out ranges of a growing buffer. Freed ranges are used again for
    // objects of the same size, which is what edits produce.
    struct Pool {
        GLuint buffer = 0;
        std::size_t item_size = 0, used = 0, capacity = 0;
        std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> spare;
        bool reserve(std::size_t items); // true when the buffer is a new one
        std::uint32_t take(std::uint32_t count, bool& moved);
        void give_back(std::uint32_t first, std::uint32_t count);
        void clear();
    };
    struct Part {
        MaterialId material = 0;
        std::uint32_t first = 0, count = 0;
    };
    struct Geometry {
        std::uint32_t vertex = 0, vertices = 0, index = 0, indices = 0, edge = 0, edges = 0;
        std::vector<Part> parts;
    };
    // Neighbouring brushes and patches joined into one piece, so that the card
    // gets a few thousand draws instead of a hundred thousand. Selected and
    // see-through objects are left out and drawn one by one.
    struct Chunk {
        std::vector<std::uint32_t> members;
        std::uint32_t index = 0, index_room = 0, edge = 0, edge_room = 0;
        std::uint32_t edges = 0, tool_edges = 0; // tool surfaces come last
        std::vector<Part> parts;
        Aabb bounds;
        std::size_t shown = 0;
        bool dirty = false;
    };
    struct Instance {
        float rows[3][4];
        float color[4];
        std::uint32_t vertex, flags, unused[2];
    };
    struct ModelGeometry {
        std::shared_ptr<const Geometry> geometry;
        const Model* source = nullptr;
    };
    struct Program {
        GLuint id = 0;
        std::unordered_map<std::string_view, GLint> places;
        GLint at(std::string_view name) const { return places.find(name)->second; }
    };
    struct DrawCommand {
        std::uint32_t count, instances, first;
        std::int32_t vertex;
        std::uint32_t instance;
    };
    struct LineCommand {
        std::uint32_t count, instances, first, instance;
    };
    struct SeeThrough {
        double distance;
        MaterialId material;
        DrawCommand command;
    };

    MapRenderer() = default;
    Status make_programs();
    void attach_buffers();
    void upload(Geometry& geometry, std::span<const MeshVertex> vertices, std::span<const std::uint32_t> indices, std::span<const std::uint32_t> edges);
    void release(const Geometry& geometry);
    void place_in_chunks(const Scene& scene, const std::vector<std::uint32_t>& objects);
    void touch(std::uint32_t object); // its chunk is out of date
    void build_chunks(const Scene& scene, const Materials& materials);
    void build_chunk(Chunk& chunk, const Scene& scene);
    void set_instance(std::uint32_t object, const Scene& scene);
    void send_instances(std::uint32_t first, std::uint32_t count);
    std::byte* take_commands(std::size_t bytes, std::size_t& offset);
    void use_material(const Materials::Material& material, const DrawOptions& options);
    void draw_game(const Scene& scene, const View& view, const DrawOptions& options, const Materials& materials);
    static void set_blend(BlendMode mode);
    void collect_lights(const Scene& scene, const View& view);

    Pool vertices_, indices_, edges_;
    GLuint surfaces_array_ = 0, lines_array_ = 0, empty_array_ = 0;
    GLuint instance_buffer_ = 0, light_buffer_ = 0;
    std::size_t instance_capacity_ = 0;
    Program surface_, line_, outline_, grid_, overlay_, compiled_, game_;
    GLuint overlay_buffer_ = 0;
    std::size_t overlay_room_ = 0, overlay_lines_ = 0;
    GLuint compiled_array_ = 0, compiled_vertices_ = 0, compiled_indices_ = 0, compiled_lights_ = 0;
    GLuint compiled_sorted_ = 0; // the indices by material
    std::vector<CompiledPart> compiled_parts_;
    std::vector<Prop> props_;
    std::size_t compiled_count_ = 0;

    // One entry per scene object. Brushes own their geometry, models share it.
    std::vector<std::shared_ptr<const Geometry>> geometry_;
    std::vector<bool> owns_;
    std::vector<Instance> instances_;
    std::shared_ptr<const Geometry> box_;
    std::unordered_map<std::string, ModelGeometry> models_;
    std::vector<std::uint32_t> selected_;

    std::vector<Chunk> chunks_;
    std::vector<std::uint32_t> chunk_of_;           // by object, or none
    std::vector<std::uint32_t> index_copy_, edge_copy_; // what the two pools hold
    std::vector<std::uint8_t> kinds_;               // by material, as the chunks were built
    std::vector<std::uint32_t> loose_, lights_;     // objects that are in no chunk, and lights
    // What build_chunks() must know of each object, so that it need not visit
    // all geometry after every change. 0 when it has to look again.
    static constexpr std::uint8_t trait_known = 1, trait_shown = 2, trait_blended = 4, trait_light = 8;
    std::vector<std::uint8_t> traits_;
    bool chunks_old_ = true;

    // Draw commands, in three parts so that the card can still read the last two.
    static constexpr std::size_t ring_parts = 3;
    GLuint command_buffer_ = 0;
    std::byte* commands_ = nullptr;
    std::size_t ring_size_ = 0, ring_used_ = 0, ring_part_ = 0;
    std::array<GLsync, ring_parts> fences_{};

    // Kept between frames, so that drawing does not allocate.
    std::vector<std::uint32_t> visible_;
    std::vector<std::uint32_t> visible_chunks_;
    std::vector<std::pair<std::uint32_t, Part>> pieces_; // with the first vertex
    std::vector<std::uint32_t> joined_;
    std::vector<std::uint32_t> counts_, starts_;
    std::vector<std::uint8_t> passes_;
    std::vector<SeeThrough> see_through_;
    std::vector<std::pair<double, std::uint32_t>> near_lights_;
    DrawStats stats_;
    bool stats_old_ = false;
};

} // namespace spline
