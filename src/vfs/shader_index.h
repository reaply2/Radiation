#pragma once
// Which textures exist: shaders defined in scripts/*.shader, and image files.
#include "vfs/shader_script.h"
#include "vfs/vfs.h"

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace spline {

// Only names under textures/ can go on a brush. "textures/pak/models/x/y" is
// our name for the picture of "models/x/y", so that all pictures of the game can
// be used. The game knows it from a shader that goes with the compiled map.
constexpr std::string_view pak_folder = "textures/pak/";
constexpr std::size_t max_texture_name = 63; // MAX_QPATH in q_shared.h, with its end

class ShaderIndex {
public:
    struct Entry {
        ShaderDef def;
        std::uint32_t file = 0; // index into files()
    };

    static ShaderIndex build(const Vfs& vfs, GameKind kind, Job* job = nullptr);

    // Names as in the game, such as "textures/common/caulk". Null when no
    // script defines it.
    const Entry* find(std::string_view name) const;
    bool exists(const Vfs& vfs, std::string_view name) const; // a shader or an image
    // The image file the game would load for this name, or an empty string.
    std::string image_file(const Vfs& vfs, std::string_view name) const;
    // The file that shows best what a name looks like: the editor image, else the
    // first stage that has one. Empty when there is none.
    std::string picture(const Vfs& vfs, std::string_view name) const;

    std::size_t size() const { return entries_.size(); }
    const std::unordered_map<std::string, Entry>& entries() const { return entries_; } // by name in lower case
    const std::vector<std::string>& files() const { return files_; }
    const std::vector<Error>& problems() const { return problems_; }

private:
    GameKind kind_ = GameKind::etlegacy;
    std::unordered_map<std::string, Entry> entries_;
    std::vector<std::string> files_;
    std::vector<std::shared_ptr<const std::string>> texts_;
    std::vector<Error> problems_;
};

} // namespace spline
