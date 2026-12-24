#pragma once
// The compiled map in the view: its light, its portals, and what the game
// draws from where the camera is.
#include "map/bsp.h"
#include "render/map_renderer.h"
#include "ui/editor.h"

namespace spline {

class CompiledView {
public:
    CompiledView(Editor& editor, MapRenderer& renderer, Materials& materials) : editor_(editor), renderer_(renderer), materials_(materials) {}

    // Reads a .bsp and the .prt beside it in a job. An empty path forgets them.
    void load(const std::filesystem::path& bsp);
    bool loaded() const { return map_ != nullptr; }
    bool loading() const { return job_ != nullptr; }

    void look_from(Vec3 eye); // before drawing: which part of the map this is
    std::string text() const; // one line about it
    void place_props(); // before drawing DrawMode::game: the models that the game puts into the map
    bool has_light() const { return map_ && map_->light_count > 0; }
    // Adds the portals. Those of the camera's part are brighter.
    void add_portals(std::vector<OverlayLine>& lines) const;

    bool portals = false, only_visible = false;
    std::uint64_t version = 1; // grows when a picture must be drawn again

private:
    Editor& editor_;
    MapRenderer& renderer_;
    Materials& materials_;
    std::shared_ptr<const BspMap> map_;
    std::vector<BspPortal> portals_;
    JobPtr job_;
    std::filesystem::path path_;
    int cluster_ = -1, shown_ = -2;
    std::size_t seen_ = 0, triangles_ = 0;
};

} // namespace spline
