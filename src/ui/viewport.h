#pragma once
// The pictures of the map: one 3D view, or 3D with three flat views.
#include "render/map_renderer.h"
#include "ui/actions.h"
#include "ui/editor.h"
#include "ui/compiled_view.h"
#include "ui/tools.h"

#include <optional>
#include <array>

namespace spline {

const char* to_string(DrawMode mode); // as shown in menus
DrawMode draw_mode_from(std::string_view id);
const char* draw_mode_id(DrawMode mode); // as stored in the settings

class Viewports {
public:
    Viewports(Editor& editor, MapRenderer& renderer, Materials& materials);

    // Inside the "Map" window. The hint for the current tool goes to the status bar.
    void draw(double seconds, float seconds_passed);
    void scene_changed() { ++scene_version_; }
    void materials_changed() { ++materials_version_; }
    void frame_all();
    void frame_selection();
    void show(ObjectId object); // selects it and moves the cameras to it
    void look_at(Vec3 place); // all views

    // Pictures must be drawn again without an event.
    bool moving() const { return flying_ || (editor_.settings.animate && !editor_.settings.calm) || tools_.animating(); }
    bool flying() const { return flying_; }
    Tools& tools() { return tools_; }
    const Tools& tools() const { return tools_; }
    Vec3 seen_from_camera(Vec3 way) const; // right, away, up as the nearest axes of the map
    std::function<void()> on_menu; // a right click that did not fly
    std::optional<Vec3> menu_place() const { return menu_place_; } // under the mouse then
    void look(double x, double y) { look_x_ += x, look_y_ += y; } // mouse movement while the pointer is locked
    const std::string& hint() const { return hint_; }
    const std::string& place() const { return place_; } // coordinates under the mouse
    Camera& camera() { return camera_; }
    CompiledView compiled;
    std::function<const std::vector<Vec3>&()> leak_line; // drawn in red over everything
    const FlatCamera& flat(std::size_t view) const { return panes_[view].flat; } // 1 to 3
    ImVec2 middle() const { return middle_; } // of the 3D view, on the screen
    ImVec2 size() const { return size_; }     // of the 3D view
    DrawOptions options(double seconds) const;
    Image picture(const View& view, DrawOptions options); // without selection, grid and lines. Slow
    bool pictures_ready() const { return compiled.loaded() && !compiled.loading() && !materials_.busy() && !materials_.waiting(); }

private:
    struct Pane {
        FlatCamera flat;
        bool perspective = false;
        ViewTarget target;
        std::optional<Aabb> frame; // to look at as soon as the size is known
        std::vector<double> drawn; // everything the last picture depended on
    };
    void place_props(); // when something changed since the last time
    void frame_flat(const Aabb& box);
    void draw_pane(Pane& pane, float width, float height, double seconds, float seconds_passed);
    void fly(float seconds_passed);
    void flat_input(Pane& pane, const View& view, double x, double y);
    void right_click(const PaneInput& pane);

    Editor& editor_;
    MapRenderer& renderer_;
    Materials& materials_;
    Camera camera_;
    std::array<Pane, 4> panes_;
    std::uint64_t scene_version_ = 0, materials_version_ = 0, overlay_version_ = 0, drawn_selection_ = UINT64_MAX, props_scene_ = UINT64_MAX, props_compiled_ = 0;
    Tools tools_;
    bool flying_ = false, orbiting_ = false, flat_used_ = false; // the last click was in a flat view
    double turned_ = 0;       // while the right button is down, in pixels
    std::optional<Vec3> menu_place_;
    Vec3 orbit_center_;
    double look_x_ = 0, look_y_ = 0;
    std::vector<OverlayLine> lines_;
    std::uint64_t lines_compiled_ = 0;
    std::string hint_, place_;
    ImVec2 middle_, size_;
};

} // namespace spline
