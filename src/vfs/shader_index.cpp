#include "vfs/shader_index.h"

#include "core/jobs.h"
#include "core/profile.h"

namespace spline {

Result<std::vector<std::string>> shader_names(std::string_view script) {
    // The rules of COM_ParseExt (q_shared.c in both games): words end at white
    // space, quotes group, and comments are // and /* */.
    std::vector<std::string> names;
    int depth = 0;
    std::size_t line = 1;
    for (std::size_t at = 0; at < script.size();) {
        const char c = script[at];
        const std::string_view rest = script.substr(at);
        if (static_cast<unsigned char>(c) <= 32) {
            line += c == '\n';
            ++at;
        } else if (rest.starts_with("//")) {
            at = std::min(script.find('\n', at), script.size());
        } else if (rest.starts_with("/*")) {
            const std::size_t end = script.find("*/", at + 2);
            const std::size_t next = end == std::string_view::npos ? script.size() : end + 2;
            for (; at < next; ++at) line += script[at] == '\n';
        } else {
            std::string_view word;
            if (c == '"') {
                const std::size_t end = std::min(script.find('"', at + 1), script.size());
                word = script.substr(at + 1, end - at - 1);
                at = std::min(end + 1, script.size());
            } else {
                std::size_t end = at;
                while (end < script.size() && static_cast<unsigned char>(script[end]) > 32) ++end;
                word = script.substr(at, end - at);
                at = end;
                if (word == "{") {
                    ++depth;
                    continue;
                }
                if (word == "}") {
                    if (--depth < 0) return Error{ErrorCode::corrupt, "there is a \"}\" too many.", "line " + std::to_string(line), ""};
                    continue;
                }
            }
            if (depth == 0 && !word.empty()) names.emplace_back(word);
        }
    }
    if (depth > 0) return Error{ErrorCode::corrupt, "a \"{\" is never closed.", "", ""};
    return names;
}

ShaderIndex ShaderIndex::build(const Vfs& vfs, GameKind kind, Job* job) {
    SPLINE_ZONE("ShaderIndex::build");
    ShaderIndex index;
    index.kind_ = kind;
    for (const std::string_view file : vfs.list("scripts/", ".shader")) {
        if (job && job->cancel_requested()) break;
        auto text = vfs.read(file);
        auto names = text ? shader_names(*text) : Result<std::vector<std::string>>(text.error());
        if (!names) {
            Error error = names.error();
            error.where = std::string(file) + (error.where.empty() ? "" : ", " + error.where);
            index.problems_.push_back(std::move(error));
            continue;
        }
        for (const std::string& name : *names) index.names_.insert(normalize_asset_name(name));
    }
    return index;
}

bool ShaderIndex::exists(const Vfs& vfs, std::string_view name) const {
    std::string base = normalize_asset_name(name);
    if (names_.contains(base)) return true;
    if (const std::size_t dot = base.rfind('.'); dot != std::string::npos && base.find('/', dot) == std::string::npos) base.resize(dot);
    if (names_.contains(base)) return true;
    // R_LoadImage in tr_image.c of the original, imageLoaders in tr_common.c of ET: Legacy.
    for (const char* extension : {".tga", ".jpg"}) {
        if (vfs.contains(base + extension)) return true;
    }
    if (kind_ == GameKind::etlegacy) {
        for (const char* extension : {".png", ".jpeg", ".pcx", ".bmp"}) {
            if (vfs.contains(base + extension)) return true;
        }
    }
    return false;
}

} // namespace spline
