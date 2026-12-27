#include "ui/compiled_view.h"

#include "build/blend.h"
#include "core/file_io.h"
#include "core/platform.h"
#include "vfs/shader_script.h"

#include <algorithm>
#include <map>

namespace spline {
namespace {

// The triangles by shader, and what our own shaders are made of. The list of the
// game files does not know those, because they were just written.
struct Sorted {
    std::vector<std::uint32_t> indices;
    struct Run {
        std::string shader, second; // second: a picture over it
        std::uint32_t first = 0, count = 0;
    };
    std::vector<Run> runs;
};

// `made` are the shaders that q3map2 wrote. It makes copies of shaders with light
// pictures in files, and calls them <map>/<number>.
Sorted sort_by_shader(const BspMap& map, const std::string& own_shaders, const std::string& made) {
    std::map<std::string, std::pair<std::string, std::string>> made_of;
    if (auto script = parse_shader_script(own_shaders)) {
        const auto plain = [](const std::string& image) { return image.substr(0, image.rfind('.')); };
        for (const ShaderDef& def : script->shaders) {
            std::vector<std::string> pictures;
            for (const ShaderStage& s : def.stages) {
                if (!s.map.empty() && s.map[0] != '$') pictures.push_back(plain(s.map));
            }
            if (!pictures.empty()) made_of[ascii_lower(def.name)] = {pictures[0], pictures.size() > 1 ? pictures[1] : std::string()};
        }
        // Skies are whole copies, so the first one looks the same.
        for (std::size_t at = own_shaders.find(copy_mark); at != std::string::npos; at = own_shaders.find(copy_mark, at + 1)) {
            const std::size_t end = own_shaders.find('\n', at), next = end == std::string::npos ? end : own_shaders.find('\n', end + 1);
            if (next == std::string::npos) break;
            made_of[ascii_lower(own_shaders.substr(end + 1, next - end - 1))] = {own_shaders.substr(at + copy_mark.size(), end - at - copy_mark.size()), {}};
        }
    }
    std::map<std::string, std::pair<std::string, std::string>> copies;
    if (auto script = parse_shader_script(made)) for (const ShaderDef& def : script->shaders) {
        std::pair<std::string, std::string> pictures;
        for (const ShaderStage& s : def.stages) {
            if (s.map.empty() || s.map[0] == '$' || s.map == "-" || ascii_lower(s.map).starts_with("maps/")) continue;
            const std::string image = s.map.substr(0, s.map.rfind('.'));
            if (pictures.first.empty()) pictures.first = image;
            else if (pictures.second.empty() && s.blend == BlendMode::alpha) pictures.second = image; // the other texture of painted ground
        }
        if (!pictures.first.empty()) copies[ascii_lower(def.name)] = std::move(pictures);
    }
    std::vector<std::vector<std::uint32_t>> by_shader(map.shaders.size());
    for (std::uint32_t s = 0; s < map.surfaces.size(); ++s) {
        if (map.surfaces[s].count > 0 && map.surfaces[s].shader < by_shader.size()) by_shader[map.surfaces[s].shader].push_back(s);
    }
    Sorted out;
    for (std::size_t i = 0; i < by_shader.size(); ++i) {
        if (by_shader[i].empty()) continue;
        const auto first = static_cast<std::uint32_t>(out.indices.size());
        for (const std::uint32_t s : by_shader[i]) {
            const auto from = map.indices.begin() + map.surfaces[s].first;
            out.indices.insert(out.indices.end(), from, from + map.surfaces[s].count);
        }
        const std::string name = ascii_lower(map.shaders[i]);
        const auto it = name.starts_with("textures/spline/") ? made_of.find(name) : made_of.end();
        const auto copy = copies.find(name);
        const auto count = static_cast<std::uint32_t>(out.indices.size()) - first;
        if (copy != copies.end()) out.runs.push_back({copy->second.first, copy->second.second, first, count});
        else if (it != made_of.end()) out.runs.push_back({it->second.first, it->second.second, first, count});
        else out.runs.push_back({name, {}, first, count});
    }
    return out;
}

} // namespace


void CompiledView::load(const std::filesystem::path& bsp) {
    if (job_) job_->cancel();
    job_.reset();
    path_ = bsp;
    if (bsp.empty()) {
        map_.reset();
        portals_.clear();
        renderer_.set_compiled(nullptr);
        cluster_ = -1, shown_ = -2;
        ++version;
        return;
    }
    job_ = editor_.jobs.submit("Read the compiled map", [this, bsp, &jobs = editor_.jobs](Job&) {
        std::shared_ptr<const BspMap> map;
        std::vector<BspPortal> openings;
        auto sorted = std::make_shared<Sorted>();
        std::string problem;
        if (const auto data = read_file(bsp, 512u << 20)) {
            if (auto made = parse_bsp(*data)) {
                map = std::make_shared<BspMap>(std::move(*made));
                const auto shaders = [&](const char* start) {
                    auto text = read_file(bsp.parent_path().parent_path() / "scripts" / (std::filesystem::path(start) += bsp.stem()).concat(".shader"), 16u << 20);
                    return text ? std::move(*text) : std::string();
                };
                *sorted = sort_by_shader(*map, shaders("spline_"), shaders("q3map2_"));
            }
            else problem = made.error().text();
        }
        if (const auto text = read_file(std::filesystem::path(bsp).replace_extension(".prt"), 256u << 20)) {
            if (auto made = parse_portals(*text)) openings = std::move(*made);
        }
        jobs.post_to_main([this, bsp, map, sorted, openings = std::move(openings), problem]() mutable {
            if (bsp != path_) return;
            job_.reset();
            if (!problem.empty()) editor_.report(Severity::warning, problem);
            map_ = map;
            portals_ = std::move(openings);
            renderer_.set_compiled(map_.get());
            std::vector<MapRenderer::CompiledPart> parts;
            for (const Sorted::Run& run : sorted->runs) {
                parts.push_back({materials_.find(run.shader), run.first, run.count, false});
                if (!run.second.empty()) parts.push_back({materials_.find(run.second), run.first, run.count, true});
            }
            renderer_.set_compiled_parts(sorted->indices, std::move(parts));
            cluster_ = -1, shown_ = -2;
            ++version;
        });
    });
}

void CompiledView::place_props() {
    std::vector<MapRenderer::Prop> props;
    if (map_) {
        for (const Entity& e : editor_.document().content().entities) {
            if (!e.primitives.empty()) continue;
            // These are part of the compiled map, or places where nothing stands.
            const std::string kind = ascii_lower(e.classname());
            if (kind == "misc_model" || kind == "light" || kind.starts_with("info_") || kind.starts_with("team_ctf_bluespawn") || kind.starts_with("team_ctf_redspawn") || kind.starts_with("trigger_") || kind.starts_with("target_")) continue;
            const auto slot = editor_.scene().find(e.id);
            if (!slot || !editor_.scene().model(editor_.scene().objects()[*slot].model)) continue;
            props.push_back({*slot, map_->light_at(editor_.scene().objects()[*slot].bounds.center())});
        }
    }
    renderer_.set_props(std::move(props));
}

void CompiledView::look_from(Vec3 eye) {
    if (!map_) return;
    const int cluster = map_->cluster_at(eye);
    if (cluster != cluster_) {
        cluster_ = cluster;
        seen_ = 0;
        for (int c = 0; c < map_->clusters; ++c) seen_ += cluster >= 0 && map_->sees(cluster, c);
        ++version;
    }
    const int wanted = only_visible ? cluster_ : -1;
    if (wanted == shown_) return;
    shown_ = wanted;
    const std::vector<std::uint32_t> indices = map_->visible_indices(wanted);
    triangles_ = indices.size() / 3;
    renderer_.show_compiled(indices);
    ++version;
}

std::string CompiledView::text() const {
    if (job_) return "Reading the compiled map";
    if (!map_) return "Nothing is compiled yet. Press Compile, and the light appears here.";
    if (cluster_ < 0) return "The camera is outside the map or in a wall";
    if (map_->clusters == 0) return "This map was compiled without visibility, so the game draws all of it";
    std::string out = "Part " + std::to_string(cluster_ + 1) + " of " + std::to_string(map_->clusters) + ", from here the game draws " + std::to_string(seen_) + " parts";
    if (only_visible) out += " with " + std::to_string(triangles_) + " triangles";
    return out;
}

void CompiledView::add_portals(std::vector<OverlayLine>& lines) const {
    if (!portals) return;
    for (const BspPortal& p : portals_) {
        const bool here = cluster_ >= 0 && (p.clusters[0] == cluster_ || p.clusters[1] == cluster_);
        if (only_visible && map_ && cluster_ >= 0 && !here && !map_->sees(cluster_, p.clusters[0]) && !map_->sees(cluster_, p.clusters[1])) continue;
        const std::uint32_t color = here ? 0xFF40D8FFu : 0xB0FFB060u;
        for (std::size_t i = 0; i < p.points.size(); ++i) {
            const Vec3 &a = p.points[i], &b = p.points[(i + 1) % p.points.size()];
            lines.push_back({{static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z)}, color, {static_cast<float>(b.x), static_cast<float>(b.y), static_cast<float>(b.z)}, color});
        }
    }
}

} // namespace spline
