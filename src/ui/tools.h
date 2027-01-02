#pragma once
// The tools on the left: what the mouse does in the map, the row of options
// above it, and the arrows, dots and sizes that are drawn over it.
#include "map/blocker.h"
#include "map/links.h"
#include "map/site.h"
#include "map/stairs.h"
#include "render/camera.h"
#include "ui/actions.h"
#include "ui/bot_tools.h"
#include "ui/editor.h"
#include "ui/terrain_tool.h"
#include "ui/quick_tools.h"
#include "ui/vehicle_extra.h"
#include "ui/vehicle_tool.h"

#include <array>

namespace spline {

enum class Tool { select, rotate, faces, points, cut, paint, opening, room, block, ramp, stairs, spiral, cylinder, cone, arch, ball, curve, entity, path, bots, terrain, site, blocker, vehicle, roadblock, cargo, base, supplies, post, nest, fence };

struct ToolInfo {
    Tool tool;
    const char* id;    // of its action
    const char* name;
    const char* help;
    const char* icon;  // lines on a 10 by 10 grid, see draw_icon
    ImGuiKeyChord keys;
};
std::span<const ToolInfo> all_tools();

// Draws "x y x y, x y x y" as lines.
void draw_icon(ImDrawList* list, const char* icon, ImVec2 at, float size, ImU32 color);

// Check marks for what an invisible block stops. True when the user changed one.
bool draw_blocks(Blocks& blocks, GameKind game);

// One view and the mouse in it.
struct PaneInput {
    View view;
    ImVec2 corner;
    double x = 0, y = 0;    // of the mouse, from the corner
    bool hovered = false;
    int number = 0;
    bool flat() const { return view.kind != ViewKind::perspective; }
};

// Draws a line of the map over a view, also when an end is behind the camera.
void draw_map_line(const PaneInput& pane, ImDrawList* list, Vec3 a, Vec3 b, ImU32 color, float width);

class Tools {
public:
    explicit Tools(Editor& editor) : bots(editor), terrain(editor), vehicle(editor), vehicle_extra(editor), quick(editor), editor_(editor) {}

    Tool tool() const { return tool_; }
    void choose(Tool tool);
    BotTools bots;
    TerrainTool terrain;
    VehicleTool vehicle;
    VehicleExtra vehicle_extra; // roadblocks, and gold to steal
    QuickTools quick;           // team bases, cabinets and fences
    // The stairs among what is selected, for the switch above the map and in the Inspector.
    const std::vector<FoundStairs>& stairs();
    void set_stairs_fit(bool fit);
    void set_stairs_railing(bool railing);
    void block_selection(); // an invisible block around what is selected
    void change_vehicle(const Vehicle& changed); // the tool with the way of this one
    void place(std::string classname, std::string key = {}, std::string value = {}); // the entity tool with this class
    // Escape: first the running drag, then the tool, then the selection.
    void cancel();
    void stop_drag(); // takes it back
    bool waiting() const { return line_ready_ || tool_ == Tool::path || (tool_ == Tool::terrain && terrain.waiting()) || (tool_ == Tool::vehicle && vehicle.ready()) || (tool_ == Tool::fence && quick.ready()); } // for Enter
    bool confirm(); // Enter. False when there was nothing to confirm

    const std::string& entity() const { return entity_; }
    void set_entity_value(const std::string& value) { entity_value_ = value; }

    void draw_options(); // one line of settings for the tool
    // The left mouse button in a view. Call it once per view and frame.
    void input(const PaneInput& pane);
    void draw(const PaneInput& pane, ImDrawList* list);
    std::string hint(const PaneInput& pane) const;
    bool dragging() const { return drag_ != Drag::none || bots.dragging() || terrain.dragging() || vehicle.dragging(); }
    // The arrows as they were drawn last, in pixels of their view. For tests.
    struct ShownArrow { int axis; ImVec2 from, to; };
    std::vector<ShownArrow> shown_arrows() const;

    // For the pickers in the options.
    std::function<void(const PaneInput&, ImDrawList*)> draw_more; // on top of every tool
    std::function<void(const char* id)> on_make; // runs an action of this name
    std::function<void(const std::string& name, float side)> draw_texture;
    bool animating() const { return (play_path_ && !links_.empty()) || terrain.sculpting(); } // a path is played, or the ground moves
    double view_yaw = 0; // new spawn points look the same way as the camera

private:
    enum class Drag { none, sweep, push, box, plane, axis, resize, turn, shape, opening, line, points };
    enum class HandleKind { arrow, push, dot, ring, point };
    struct Handle {
        HandleKind kind;
        int axis = 0;
        bool upper = true;
        ImVec2 at, end;        // in the view
        std::size_t point = 0; // index into points_
    };
    // Points on brushes and patches that can be dragged.
    struct Grip {
        Vec3 at;
        std::vector<Vec3> corners; // that move along
    };

    // Where the arrows start: the middle of the selection, or a place in it that can be seen.
    Vec3 arrow_place(const PaneInput& pane, const Aabb& box) const;
    void select_whole(const FaceRef& face, bool add); // all sides of its brush
    std::optional<FaceRef> face_under(const PaneInput& pane) const;
    void draw_face(const PaneInput& pane, ImDrawList* list, const FaceRef& face, ImU32 line, ImU32 fill) const;
    struct FacePlace {
        Vec3 middle, normal;
    };
    std::optional<FacePlace> place_of(const FaceRef& face) const;
    void make_handles(const PaneInput& pane);
    const Handle* handle_under(const PaneInput& pane) const;
    void begin(const PaneInput& pane);
    void update(const PaneInput& pane);
    void finish(const PaneInput& pane);
    void click(const PaneInput& pane);

    double snap(double value) const;
    Vec3 snap(Vec3 value) const;
    // The place to build on under the mouse.
    std::optional<Vec3> ground(const PaneInput& pane) const;
    std::optional<Vec3> on_plane(const PaneInput& pane, Vec3 point, Vec3 normal) const;
    Aabb shape_box(const PaneInput& pane, Vec3 a, Vec3 b) const;
    Aabb beside_walls(Aabb inside) const; // walls of a new room meet those that are there
    void make_shape(const PaneInput& pane, bool one_click);
    struct Opening {
        Vec3 corners[4];
        Vec3 inwards;
        double depth = 0;
    };
    std::optional<Opening> opening_at(const PaneInput& pane, bool one_click) const;
    void cut_opening(const Opening& opening);
    std::optional<Plane> cut_plane() const;
    void apply_cut(Keep keep);
    std::optional<Vec3> entity_place(const PaneInput& pane, std::string_view classname) const;
    void add_entity(const PaneInput& pane);
    void add_path_point(const PaneInput& pane);
    Vec3 place_of(std::uint32_t entity) const; // its origin, or the middle of its brushes
    void find_grips();
    void typed_input();
    std::vector<double> typed_numbers() const;
    void done_with_tool();
    Blocks chosen_blocks() const; // of the settings, as this game can do them
    void tell_about_sky(); // when a shape did not get the chosen texture
    void draw_measure(const PaneInput& pane, ImDrawList* list) const;
    void draw_links(const PaneInput& pane, ImDrawList* list);
    void draw_facings(const PaneInput& pane, ImDrawList* list) const;
    double start_yaw() const;

    Editor& editor_;
    Tool tool_ = Tool::select;
    Drag drag_ = Drag::none;
    int pane_ = -1;             // where the button went down
    bool pressed_ = false;
    double press_x_ = 0, press_y_ = 0;
    Vec3 start_, now_;          // in the map
    Vec3 plane_normal_{0, 0, 1};
    int axis_ = 0;
    bool upper_ = true, copy_ = false;
    Aabb box_;                  // of the selection when the drag began
    std::vector<ObjectId> objects_; // that the drag changes
    std::vector<ObjectId> made_;
    std::vector<FaceRef> pushed_; // the sides that the drag moves
    Vec3 push_normal_;
    double amount_ = 0;         // of the drag: units or degrees
    Vec3 offset_, start_anchor_;
    std::string typed_, error_;

    std::vector<Handle> handles_;
    std::optional<Hit> wall_;   // where an opening began
    Vec3 wall_normal_;
    bool line_ready_ = false;
    std::vector<ObjectId> line_objects_;

    std::vector<Grip> grips_;
    std::vector<std::size_t> chosen_grips_;
    std::uint64_t grips_version_ = UINT64_MAX;
    std::vector<FoundStairs> stairs_;
    std::array<std::uint64_t, 3> stairs_state_{UINT64_MAX, UINT64_MAX, UINT64_MAX};
    int grip_mode_ = 0, grips_mode_ = 0; // corners, edges, sides

    bool several_ = false;      // the tool stays after use
    bool window_opening_ = false;
    double door_width_ = 64, door_height_ = 112, window_width_ = 96, window_height_ = 64;
    CurveKind curve_ = CurveKind::pipe;
    bool caps_ = true;
    double turn_step_ = 15;
    std::string entity_ = "light", entity_key_, entity_value_;
    ObjectId last_path_ = 0;    // the point that the next one follows

public:
    // Something that engineers build. First a click on it, then one for the crates.
    bool rock_ = false; // of the ball tool
    enum class Site { thing, crates, move_crates, other_thing };
    void change_site(const BuildingSite& site, Site step);
    TemplateOptions site;
    Site site_step() const { return site_step_; }

private:
    void click_site(const PaneInput& pane);
    void draw_site(const PaneInput& pane, ImDrawList* list) const;
    std::vector<ObjectId> buildable_under(const PaneInput& pane) const;
    Site site_step_ = Site::thing;
    std::vector<ObjectId> site_things_;
    BuildingSite site_changed_;
    bool curved_ = true, play_path_ = false;
    double level_ = 0;          // the height that was built on last

    // Lines between entities that start each other, and spline paths.
    std::vector<EntityLink> links_;
    std::vector<Facing> facings_;
    // What stops players at the selected models.
    void update_solids();
    std::vector<std::pair<Vec3, Vec3>> solids_;
    std::uint64_t solids_version_ = UINT64_MAX;
    const void* solids_assets_ = nullptr;
    JobPtr solids_job_;
    std::uint64_t links_version_ = UINT64_MAX, links_document_ = UINT64_MAX;
};

} // namespace spline
