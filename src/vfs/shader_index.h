#pragma once
// Which textures exist: names defined in scripts/*.shader, and image files.
#include "vfs/vfs.h"

#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace spline {

class ShaderIndex {
public:
    static ShaderIndex build(const Vfs& vfs, GameKind kind, Job* job = nullptr);

    // Name as in the game, such as "textures/common/caulk".
    bool defined(std::string_view name) const { return names_.contains(normalize_asset_name(name)); }
    bool exists(const Vfs& vfs, std::string_view name) const; // a shader or an image
    std::size_t size() const { return names_.size(); }
    const std::vector<Error>& problems() const { return problems_; }

private:
    GameKind kind_ = GameKind::etlegacy;
    std::unordered_set<std::string> names_;
    std::vector<Error> problems_;
};

// The names a shader script defines, in order.
Result<std::vector<std::string>> shader_names(std::string_view script);

} // namespace spline
