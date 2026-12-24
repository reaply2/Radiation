#include "vfs/shader_index.h"

#include "core/jobs.h"
#include "core/profile.h"

namespace spline {
namespace {

std::string without_extension(std::string name) {
    const std::size_t dot = name.rfind('.');
    if (dot != std::string::npos && name.find('/', dot) == std::string::npos) name.resize(dot);
    return name;
}

} // namespace

ShaderIndex ShaderIndex::build(const Vfs& vfs, GameKind kind, Job* job) {
    SPLINE_ZONE("ShaderIndex::build");
    ShaderIndex index;
    index.kind_ = kind;
    // ScanAndLoadShaderFiles in tr_shader.c joins the files from last to first,
    // and FindShaderInShaderText takes the first match in that text. So a later
    // file wins, and inside one file the first definition wins.
    const auto files = vfs.list("scripts/", ".shader");
    for (auto file = files.rbegin(); file != files.rend(); ++file) {
        if (job && job->cancel_requested()) break;
        auto text = vfs.read(*file);
        auto script = text ? parse_shader_script(std::move(*text)) : Result<ShaderScript>(text.error());
        if (!script) {
            Error error = script.error();
            error.where = std::string(*file) + (error.where.empty() ? "" : ", " + error.where);
            index.problems_.push_back(std::move(error));
            continue;
        }
        for (ShaderDef& def : script->shaders) {
            std::string key = without_extension(normalize_asset_name(def.name));
            index.entries_.try_emplace(std::move(key), Entry{std::move(def), static_cast<std::uint32_t>(index.files_.size())});
        }
        index.files_.emplace_back(*file);
        index.texts_.push_back(std::move(script->text));
    }
    return index;
}

const ShaderIndex::Entry* ShaderIndex::find(std::string_view name) const {
    const auto it = entries_.find(without_extension(normalize_asset_name(name)));
    return it == entries_.end() ? nullptr : &it->second;
}

std::string ShaderIndex::image_file(const Vfs& vfs, std::string_view name) const {
    const std::string full = normalize_asset_name(name), base = without_extension(full);
    if (full.starts_with(pak_folder)) return image_file(vfs, std::string_view(full).substr(pak_folder.size()));
    if (full != base && vfs.contains(full)) return full;
    // R_LoadImage in tr_image.c of the original, imageLoaders in tr_common.c of
    // ET: Legacy, which also reads PCX and BMP.
    for (const char* extension : {".tga", ".jpg", ".png", ".jpeg"}) {
        if (kind_ == GameKind::et260b && (extension == std::string_view(".png") || extension == std::string_view(".jpeg"))) break;
        if (vfs.contains(base + extension)) return base + extension;
    }
    return {};
}

bool ShaderIndex::exists(const Vfs& vfs, std::string_view name) const { return find(name) || !picture(vfs, name).empty(); }

std::string ShaderIndex::picture(const Vfs& vfs, std::string_view name) const {
    if (const Entry* entry = find(name)) {
        std::string file = entry->def.editor_image.empty() ? std::string() : image_file(vfs, entry->def.editor_image);
        for (const ShaderStage& stage : entry->def.stages) {
            if (!file.empty()) break;
            if (!stage.map.empty() && stage.map[0] != '$' && stage.map[0] != '*') file = image_file(vfs, stage.map == "-" ? name : std::string_view(stage.map));
        }
        if (!file.empty()) return file;
    }
    if (const std::string full = normalize_asset_name(name); full.starts_with(pak_folder)) return picture(vfs, std::string_view(full).substr(pak_folder.size()));
    return image_file(vfs, name);
}

} // namespace spline
