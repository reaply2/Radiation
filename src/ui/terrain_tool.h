#pragma once
// The ground tool: lays out ground, sculpts it, and paints a second texture.
#include "map/terrain.h"
#include "ui/editor.h"

#include <imgui.h>

namespace spline {

struct PaneInput;

enum class GroundMode { create, raise, lower, smooth, flatten, paint, erase };

class TerrainTool {
public:
    explicit TerrainTool(Editor& editor) : editor_(editor) {}

    GroundMode mode = GroundMode::create;
    double radius = 256, strength = 128; // units, and units per second
    double spacing = 64;
    bool sky = true;

    void input(const PaneInput& pane);
    void draw(const PaneInput& pane, ImDrawList* list);
    void draw_options(const std::function<void(const std::string&, float)>& draw_texture);
    std::string hint() const;
    bool cancel(); // Escape. False when there was nothing to end
    bool dragging() const { return pressed_; }
    bool sculpting() const { return pressed_ && mode != GroundMode::create; }

private:
    std::optional<Vec3> ground(const PaneInput& pane) const; // on existing ground
    std::optional<Vec3> flat_place(const PaneInput& pane) const; // where new ground begins
    std::string sky_texture() const;
    void stroke(Vec3 at, double seconds);

    Editor& editor_;
    bool pressed_ = false, refused_ = false;
    int pane_ = -1;
    Vec3 start_, now_;
    double level_ = 0; // of flatten
    std::map<ObjectId, Patch> work_; // as the stroke leaves them
    std::map<ObjectId, double> lowest_;
};

} // namespace spline
