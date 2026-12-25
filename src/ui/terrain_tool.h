#pragma once
// The ground tool: lays out ground, sculpts and paints it, adds larger shapes
// such as roads and tunnels, and scatters models. Its settings are in a window.
#include "map/landscape.h"
#include "ui/editor.h"

#include <imgui.h>

#include <array>
#include <random>

namespace spline {

struct PaneInput;

enum class GroundMode { create, raise, lower, smooth, flatten, paint, erase, shape, scatter };

class TerrainTool {
public:
    explicit TerrainTool(Editor& editor);

    GroundMode mode = GroundMode::create;
    double radius = 256, strength = 128; // units, and units per second
    double spacing = 64;
    bool sky = true;

    // Larger shapes. After it is placed, the last one follows its settings until
    // something else changes the map.
    GroundShape shape = GroundShape::road;
    GroundSpec& settings() { return specs_[static_cast<std::size_t>(shape)]; }
    bool place(); // builds what the points say. False when that is not possible
    bool placed() const;
    void change_placed(); // after a change of the settings

    std::vector<std::string> models; // to scatter, mixed
    double apart = 1, vary = 0.25;   // 1 is the usual distance of each
    void use_model(const std::string& name); // chosen in Assets
    std::function<bool(const std::string&, float, bool)> draw_model; // a picture to click, with a frame when true
    std::function<void()> on_landscape; // the window that makes all of it at once

    void input(const PaneInput& pane);
    void draw(const PaneInput& pane, ImDrawList* list);
    // The contents of the window "Ground".
    void draw_window(const std::function<void(const std::string&, float)>& draw_texture);
    std::string hint() const;
    std::string sky_texture() const; // of the installed game, or empty
    bool cancel(); // Escape. False when there was nothing to end
    bool waiting() const { return mode == GroundMode::shape && follows_path(shape) && !points_.empty() && !placed(); } // for Enter
    bool dragging() const { return pressed_; }
    bool sculpting() const { return pressed_ && mode != GroundMode::create && mode != GroundMode::shape; }

private:
    void shape_input(const PaneInput& pane);
    void scatter(Vec3 at, bool remove);
    std::optional<std::size_t> point_under(const PaneInput& pane) const;
    std::optional<Vec3> ground(const PaneInput& pane) const; // on existing ground
    std::optional<Vec3> flat_place(const PaneInput& pane) const; // where new ground begins
    void stroke(Vec3 at, double seconds);

    Editor& editor_;
    bool pressed_ = false, refused_ = false;
    int pane_ = -1;
    Vec3 start_, now_;
    double level_ = 0; // of flatten
    std::map<ObjectId, Patch> work_; // as the stroke leaves them
    std::map<ObjectId, double> lowest_;

    std::array<GroundSpec, 9> specs_;
    std::vector<Vec3> points_;           // of the shape
    std::optional<std::size_t> grabbed_; // one of them
    std::string error_, note_;
    std::string label_;                  // of the undo step of the placed shape
    std::size_t step_ = 0;
    std::uint64_t document_ = 0;
    double seconds_ = 0;                 // that the last one took
    int count_ = 0;
    double steep_ = 38;

    struct Copy { Vec3 at; double angle, scale; std::size_t model; };
    std::string asset_;                  // the last one chosen in Assets
    bool flat_only_ = true;
    std::vector<Copy> copies_;           // of this stroke
    std::vector<ObjectId> removed_;
    std::unique_ptr<GroundHeight> height_;
    std::mt19937 random_{12345};
};

} // namespace spline
