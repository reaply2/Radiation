#pragma once
// Turns texture names into something to draw with. Images load in the
// background. Until then a surface is grey, and a missing one gets a checker.
#include "core/jobs.h"
#include "render/gl.h"
#include "vfs/image.h"
#include "vfs/shader_index.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace spline {

using MaterialId = std::uint32_t;

// The game files as they are at one moment. Jobs keep the one they started with.
struct Assets {
    std::shared_ptr<const Vfs> vfs;
    ShaderIndex shaders;
    GameKind kind = GameKind::etlegacy;
};
using AssetsPtr = std::shared_ptr<const Assets>;

// What to draw for a name, worked out without OpenGL.
struct Surface {
    std::string image; // file, or empty
    BlendMode blend = BlendMode::none;
    double opacity = 1;
    double alpha_above = -1;
    bool alpha_below = false, clamp = false, two_sided = false;
    bool tool = false; // not drawn in the game, such as caulk and clip
    bool sky = false, fog = false;
    bool self_lit = false; // no light falls on it
    double cloud_height = 512;
    std::array<double, 3> fog_color{};
    std::vector<std::string> sky_images; // rt, lf, bk, ft, up, dn or nothing
    std::array<double, 3> tint{1, 1, 1};
    TexMotion motion;
};
Surface resolve_surface(const Assets& assets, std::string_view name);

class Materials {
public:
    struct Material {
        std::string name;
        Surface surface;
        GLuint texture = 0;
        GLuint sky_box = 0; // array texture with six layers
        int width = 64, height = 64;
        bool ready = false, missing = false;
        bool hidden_side = false; // caulk
        bool plain = false; // a tool surface without a picture, drawn in its colour
        std::uint64_t stamp = 0; // of the files it came from
        std::array<float, 3> color{0.5f, 0.5f, 0.5f}; // from the name, for the flat mode
    };

    explicit Materials(JobSystem& jobs, float max_anisotropy);
    ~Materials();
    Materials(const Materials&) = delete;
    Materials& operator=(const Materials&) = delete;

    // Loads everything again that differs in the new files.
    void set_assets(AssetsPtr assets);
    MaterialId find(std::string_view name); // starts loading when it is new
    const Material& operator[](MaterialId id) const { return materials_[id]; }
    std::size_t size() const { return materials_.size(); }

    // Sends finished images to the graphics card for about this long.
    // True when something changed.
    bool upload(double milliseconds);
    bool busy() const { return loading_ > 0; }
    bool waiting() const; // finished images are waiting for upload()

    static constexpr MaterialId plain = 0; // no texture, for entity boxes

private:
    struct Loaded {
        MaterialId id = 0;
        std::uint64_t generation = 0, stamp = 0;
        Surface surface;
        bool same = false;
        Image image;
        std::vector<Image> sky;
    };
    void load(MaterialId id);
    GLuint make_texture(const Image& image, bool clamp) const;

    JobSystem& jobs_;
    float anisotropy_;
    AssetsPtr assets_;
    std::uint64_t generation_ = 0;
    std::vector<Material> materials_;
    std::unordered_map<std::string, MaterialId> ids_;
    struct Inbox;
    std::shared_ptr<Inbox> inbox_;
    std::size_t loading_ = 0;
    GLuint white_ = 0, checker_ = 0;
};

} // namespace spline
