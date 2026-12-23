#include "map/catalogue.h"

#include "core/file_io.h"
#include "core/platform.h"

#include <nlohmann/json.hpp>

using json = nlohmann::json;

namespace spline {

const EntityKey* EntityClass::key(std::string_view key_name) const {
    for (const EntityKey& k : keys) {
        if (iequals(k.name, key_name)) return &k;
    }
    return nullptr;
}

const EntityClass* Catalogue::find(std::string_view name) const {
    const auto it = classes_.find(ascii_lower(name));
    return it == classes_.end() ? nullptr : &it->second;
}

Result<Catalogue> Catalogue::parse(std::string_view text) {
    const Error damaged{ErrorCode::corrupt, "the list of entities is damaged.", "data/catalogue/entities.json", "Install SplineEditor again."};
    const json in = json::parse(text, nullptr, false);
    if (!in.is_object() || !in.contains("entities") || !in["entities"].is_object()) return damaged;
    Catalogue out;
    try {
        for (const auto& [name, e] : in["entities"].items()) {
            EntityClass c;
            c.name = name;
            c.text = e.value("text", "");
            c.brush = e.value("brush", false);
            c.model = e.value("model", "");
            c.flags = e.value("flags", std::vector<std::string>());
            if (const auto color = e.value("color", std::vector<float>()); color.size() == 3) c.color = {color[0], color[1], color[2]};
            if (const auto box = e.value("box", std::vector<double>()); box.size() == 6) c.box = {{box[0], box[1], box[2]}, {box[3], box[4], box[5]}};
            if (e.contains("keys")) {
                for (const json& k : e["keys"]) c.keys.push_back({k.at(0), k.at(1)});
            }
            for (const std::string& game : e.value("profiles", std::vector<std::string>())) (game == "et260b" ? c.original : c.legacy) = true;
            out.classes_[ascii_lower(name)] = std::move(c);
        }
    } catch (const json::exception&) {
        return damaged;
    }
    return out;
}

Result<Catalogue> Catalogue::load(const std::filesystem::path& file) {
    const auto text = read_file(file, 16 << 20);
    if (!text) return text.error();
    return parse(*text);
}

} // namespace spline
