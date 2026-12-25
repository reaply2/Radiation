#pragma once
// The World tab: a map of the whole Earth to move over freely. The frame on it
// is the map that will be built, and can be put anywhere.
#include "render/gl.h"
#include "ui/place_panel.h"

#include <imgui.h>

#include <array>
#include <unordered_map>

namespace spline {

// The pictures of the map, which load in the background.
class WorldTiles {
public:
    explicit WorldTiles(Editor& editor) : editor_(editor) {}
    ~WorldTiles();
    WorldTiles(const WorldTiles&) = delete;
    WorldTiles& operator=(const WorldTiles&) = delete;

    void next_frame() { ++frame_, wanted_.clear(); }
    // 0 while it is not there. With `load` it is asked for, so only for what is on screen.
    GLuint get(const WorldTile& tile, bool load);
    void load_wanted(const PlaceFetch& fetch); // the last step of a frame. The first ones asked for come first
    void clear();
    bool busy() const { return jobs_ > 0; }
    std::string problem;    // empty when all is well

private:
    struct Entry { GLuint texture = 0; bool loading = false; std::uint64_t used = 0; double again = 0; int failed = 0; };
    static std::uint64_t key(const WorldTile& t) { return static_cast<std::uint64_t>(t.layer) << 60 | static_cast<std::uint64_t>(t.zoom) << 52 | static_cast<std::uint64_t>(t.x) << 26 | static_cast<std::uint64_t>(t.y); }
    void drop_oldest();

    Editor& editor_;
    std::unordered_map<std::uint64_t, Entry> entries_;
    std::vector<WorldTile> wanted_;
    std::uint64_t frame_ = 0, generation_ = 0;
    int jobs_ = 0;
    bool cleaned_ = false;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

class WorldPanel {
public:
    WorldPanel(Editor& editor, PlacePanel& place);

    void opened(); // at a random place, or where it was the last time
    void draw();
    void go(GeoPoint at, double zoom, const std::string& name); // moves the view and the frame
    void random_place();
    void build();                                               // gets what is in the frame, and then shows it in the map
    bool focused() const { return focused_; }

    GeoPoint middle() const { return from_world(middle_); }
    double zoom() const { return zoom_; }
    GeoPoint frame() const { return frame_; }
    const std::string& name() const { return name_; }
    ImVec2 screen(GeoPoint p) const; // of the last frame that was drawn
    bool loading() const { return tiles_.busy(); }
    const std::string& problem() const { return tiles_.problem; }
    ImVec2 canvas_start() const { return at_; }
    ImVec2 canvas_end() const { return {at_.x + size_.x, at_.y + size_.y}; }

    WebGet web;                                     // empty in a hidden run, so that tests never ask the real servers
    std::function<void(const char*)> open_link;     // in the browser
    std::function<void()> show_settings;            // of the place that is in the map
    WorldLayer layer = WorldLayer::streets;
    bool hills = false;

private:
    enum class Drag { none, pan, move, wide, deep, both, turn };
    void draw_bar();
    void draw_found(ImVec2 at);
    void draw_canvas(ImVec2 at, ImVec2 size);
    void draw_tiles(WorldLayer what, unsigned tint);
    void draw_side();
    void move_to(GeoPoint at);
    void zoom_by(double steps, ImVec2 around);
    void keep_inside();
    void remember();
    GeoXY world_at(ImVec2 p) const;
    double pixels() const { return 256 * std::exp2(zoom_); } // of the whole Earth
    std::array<ImVec2, 4> corners() const;
    PlaceFetch fetch() const;

    Editor& editor_;
    PlacePanel& place_;
    WorldTiles tiles_;
    PlaceServers servers_;
    std::vector<PlaceFound> places_; // to begin at
    bool read_ = false, focused_ = false;
    GeoXY middle_{0.5, 0.35};
    double zoom_ = 4;
    GeoPoint frame_{5.5, 47.25};
    std::string name_, listed_for_;
    ImVec2 at_{}, size_{};
    Drag drag_ = Drag::none;
    GeoXY grab_;
    bool moved_ = false;
    std::size_t last_random_ = SIZE_MAX;
};

} // namespace spline
