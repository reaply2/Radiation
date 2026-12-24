#pragma once
// Waypoints in the map: what the mouse does with them, and how they look.
#include "render/map_renderer.h"
#include "ui/actions.h"
#include "ui/editor.h"

namespace spline {

struct PaneInput;

enum class BotMode { select, add, link, paint, route };

class BotTools {
public:
    explicit BotTools(Editor& editor) : editor_(editor) {}

    BotMode mode = BotMode::select;
    LinkMode link = LinkMode::both;
    NavFlags flag = nav::crouch; // to paint with
    bool chain = true;           // a new point is linked with the one before it
    double brush = 24;           // pixels

    void input(const PaneInput& pane);
    void draw(const PaneInput& pane, ImDrawList* list, bool active);
    void draw_options();
    std::string hint() const;
    bool cancel(); // Escape. False when there was nothing to end
    bool dragging() const { return drag_ != Drag::none; }
    // Everything as lines, for the graphics card. Made again when something changed.
    const std::vector<OverlayLine>& lines(bool& changed);

    // The point under the mouse, or 0.
    WayId point_at(const PaneInput& pane) const;
    std::optional<ImVec2> place_of(const PaneInput& pane, WayId id) const; // on the screen, for tests

private:
    enum class Drag { none, move, box, link, paint };
    std::optional<Vec3> ground(const PaneInput& pane) const; // where a player would stand, 24 above the floor
    std::optional<std::pair<WayId, WayId>> link_at(const PaneInput& pane) const;
    std::string bots_text() const;
    void press(const PaneInput& pane);
    void drag(const PaneInput& pane);
    void release(const PaneInput& pane);
    void paint(const PaneInput& pane);

    Editor& editor_;
    Drag drag_ = Drag::none;
    bool pressed_ = false, erase_ = false;
    int pane_ = -1;
    double press_x_ = 0, press_y_ = 0;
    WayId pressed_on_ = 0;
    std::vector<WayId> painted_;
    std::vector<OverlayLine> lines_;
    std::uint64_t lines_version_ = UINT64_MAX;
};

} // namespace spline
