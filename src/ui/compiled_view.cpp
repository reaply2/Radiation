#include "ui/compiled_view.h"

#include "core/file_io.h"

#include <algorithm>

namespace spline {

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
        std::string problem;
        if (const auto data = read_file(bsp, 512u << 20)) {
            if (auto made = parse_bsp(*data)) map = std::make_shared<BspMap>(std::move(*made));
            else problem = made.error().text();
        }
        if (const auto text = read_file(std::filesystem::path(bsp).replace_extension(".prt"), 256u << 20)) {
            if (auto made = parse_portals(*text)) openings = std::move(*made);
        }
        jobs.post_to_main([this, bsp, map, openings = std::move(openings), problem]() mutable {
            if (bsp != path_) return;
            job_.reset();
            if (!problem.empty()) editor_.report(Severity::warning, problem);
            map_ = map;
            portals_ = std::move(openings);
            renderer_.set_compiled(map_.get());
            cluster_ = -1, shown_ = -2;
            ++version;
        });
    });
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
