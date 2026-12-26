#include "ui/terrain_tool.h"

#include "core/platform.h"
#include "map/solid.h"
#include "ui/theme.h"
#include "ui/tools.h"
#include "vfs/plants.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>

namespace spline {
namespace {
constexpr const char* names[] = {"New ground", "Raise", "Lower", "Smooth", "Flatten", "Paint", "Erase paint", "", "Trees, plants and rocks"};
constexpr const char* helps[] = {"Drag on the grid to lay out new ground.", "Hold the button to pull the ground up. Shift lowers.", "Hold the button to press the ground down. Shift raises.", "Takes off the edges.",
                                 "Brings everything to the height where you began.", "Paints another texture over the ground. It is the one you chose in Assets.", "Brings the first texture back.", "",
                                 "Hold the button to spread trees, bushes, grass, rocks or your own models over the ground. Shift takes them away."};
struct ShapeInfo {
    GroundShape shape;
    const char *name, *help, *width, *height;
};
constexpr ShapeInfo shapes[] = {
    {GroundShape::road, "Road", "Level from side to side, and it goes gently up and down with the hills.", "Width", ""},
    {GroundShape::ditch, "Ditch", "A trench or a dry river along the way.", "Width", "Depth"},
    {GroundShape::ridge, "Ridge", "A dam or a wall of earth along the way.", "Width", "Height"},
    {GroundShape::tunnel, "Tunnel", "Goes through a mountain, which it makes where there is none, or below the ground.", "Width inside", "Height inside"},
    {GroundShape::hill, "Hill", "Round, with soft sides.", "Across", "Height"},
    {GroundShape::plateau, "Plateau", "Flat on top, for a place to build on.", "Across the top", "Height"},
    {GroundShape::crater, "Crater", "A bowl with a rim, as from a bomb.", "Across", "Depth"},
    {GroundShape::rough, "Rough", "Small bumps, so that the ground looks natural.", "Across", "Height"},
    {GroundShape::hole, "Hole", "Takes the ground away: a shaft with walls, or the opening of a cellar.", "Across", "Depth"},
};
const ShapeInfo& info(GroundShape shape) { return *std::find_if(std::begin(shapes), std::end(shapes), [&](const ShapeInfo& s) { return s.shape == shape; }); }
double space_of(std::string_view model) {
    const Plant* plant = find_plant(normalize_asset_name(model));
    return plant ? plant->space : 160;
}
float io_drag() { return ImGui::GetIO().MouseDragMaxDistanceSqr[0]; }
} // namespace

TerrainTool::TerrainTool(Editor& editor) : editor_(editor) {
    const auto set = [&](GroundShape s, double width, double height, double edge) {
        GroundSpec& spec = specs_[static_cast<std::size_t>(s)];
        spec.shape = s, spec.width = width, spec.height = height, spec.edge = edge;
    };
    set(GroundShape::hill, 1000, 256, 128);
    set(GroundShape::crater, 320, 80, 128);
    set(GroundShape::plateau, 512, 128, 256);
    set(GroundShape::rough, 1200, 48, 128);
    set(GroundShape::hole, 256, 128, 0);
    set(GroundShape::road, 192, 0, 192);
    set(GroundShape::ditch, 128, 80, 128);
    set(GroundShape::ridge, 64, 96, 128);
    set(GroundShape::tunnel, 160, 144, 192);
    specs_[static_cast<std::size_t>(GroundShape::tunnel)].above = true;
    specs_[static_cast<std::size_t>(GroundShape::road)].even = 0.15;
}

// ---- Roads, tunnels and the like

bool TerrainTool::placed() const {
    const UndoStack& history = editor_.document().history();
    return !label_.empty() && document_ == editor_.document_version && history.position() == step_ && step_ > 0 && history.label(step_ - 1) == label_;
}

bool TerrainTool::place() {
    if (points_.empty()) return false;
    const bool again = placed();
    GroundSpec& spec = settings();
    if (shape == GroundShape::tunnel || shape == GroundShape::hole) {
        if (spec.wall.empty()) spec.wall = editor_.solid_texture();
        if (spec.floor.empty()) spec.floor = editor_.can_be_seen(editor_.settings.floor_texture) ? editor_.settings.floor_texture : spec.wall;
    }
    spec.points = points_;
    if (again) editor_.undo();
    // A name of its own, so that a later step is never taken for it.
    const std::string label = std::string(info(shape).name) + " in the ground (" + std::to_string(++count_) + ")";
    const auto clock = std::chrono::steady_clock::now();
    std::string note;
    const bool good = editor_.live(label.c_str(), [&](MapEdit& e) -> Status {
        auto made = add_ground_shape(editor_.document(), e, spec);
        if (!made) return made.error();
        note = made->note;
        if (editor_.active_layer > 0 && !made->objects.empty()) return e.set_layer(made->objects, editor_.active_layer);
        return {};
    });
    seconds_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - clock).count();
    if (!good) {
        error_ = editor_.live_error();
        editor_.cancel_live();
        if (again) editor_.redo();
        return false;
    }
    error_.clear();
    note_ = note;
    if (!editor_.finish_live()) {
        error_ = "Nothing changed here.";
        if (again) label_.clear();
        return false;
    }
    label_ = label, step_ = editor_.document().history().position(), document_ = editor_.document_version;
    return true;
}

void TerrainTool::change_placed() {
    if (placed()) place();
}

std::optional<std::size_t> TerrainTool::point_under(const PaneInput& pane) const {
    for (std::size_t i = 0; i < points_.size(); ++i) {
        double x = 0, y = 0;
        if (pane.view.project(points_[i], x, y) && std::hypot(x - pane.x, y - pane.y) < ImGui::GetFontSize() * 0.7) return i;
    }
    return std::nullopt;
}

void TerrainTool::shape_input(const PaneInput& pane) {
    if (pane.hovered && !ImGui::GetIO().KeyAlt && !pressed_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        pressed_ = true;
        pane_ = pane.number;
        grabbed_ = point_under(pane);
        const bool twice = ImGui::GetIO().MouseClickedCount[ImGuiMouseButton_Left] >= 2;
        if (grabbed_) {
            // A double click ends the way.
            if (twice && waiting() && points_.size() >= 2) pressed_ = false, place();
            return;
        }
        const auto at = ground(pane);
        if (!at) {
            pressed_ = false;
            editor_.report(Severity::info, pane.view.kind != ViewKind::perspective && pane.view.kind != ViewKind::top ? "Use the 3D view or the view from above for the ground." : "There is no ground here. Choose New ground first and drag to lay some out.");
            return;
        }
        if (placed() || !follows_path(shape)) points_.clear(), label_.clear();
        error_.clear(), note_.clear();
        const auto even = [&](double v) { return std::round(v / 8) * 8; };
        points_.push_back({even(at->x), even(at->y), at->z});
        if (follows_path(shape)) grabbed_ = points_.size() - 1;
        else place();
        return;
    }
    if (!pressed_ || pane.number != pane_) return;
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (!grabbed_ || io_drag() < 16) return;
        if (const auto at = ground(pane)) points_[*grabbed_] = {std::round(at->x / 8) * 8, std::round(at->y / 8) * 8, at->z};
        return;
    }
    pressed_ = false;
    if (grabbed_ && io_drag() >= 16) change_placed();
    grabbed_.reset();
}

// ---- Models in many places

void TerrainTool::use_model(const std::string& name) {
    if (name == asset_) return;
    asset_ = name;
    models = {name};
}

void TerrainTool::scatter(Vec3 at, bool remove) {
    const MapContent& map = editor_.document().content();
    if (remove) {
        for (const Entity& e : map.entities) {
            Vec3 origin;
            const std::string *text = e.find("origin"), *name = e.find("model");
            if (!iequals(e.classname(), "misc_model") || !text || !name || std::none_of(models.begin(), models.end(), [&](const std::string& m) { return iequals(m, *name); }) || !parse_vector(*text, origin) || std::hypot(origin.x - at.x, origin.y - at.y) > radius) continue;
            if (std::find(removed_.begin(), removed_.end(), e.id) == removed_.end()) removed_.push_back(e.id);
        }
        if (removed_.empty()) return;
        editor_.live("Remove scattered models", [&](MapEdit& e) { return e.remove(removed_); });
        return;
    }
    if (!height_ || copies_.size() >= 500 || models.empty()) return;
    std::vector<double> spaces;
    for (const std::string& m : models) spaces.push_back(space_of(m));
    struct Other { Vec3 at; double space; };
    std::vector<Other> others;
    for (const Copy& c : copies_) others.push_back({c.at, spaces[c.model]});
    for (const Entity& e : map.entities) {
        Vec3 origin;
        const std::string *text = e.find("origin"), *name = e.find("model");
        if (!iequals(e.classname(), "misc_model") || !text || !name || !parse_vector(*text, origin)) continue;
        // Those of this stroke are in the map already.
        const bool ours = std::any_of(copies_.begin(), copies_.end(), [&](const Copy& c) { return c.at == origin; });
        if (!ours && std::hypot(origin.x - at.x, origin.y - at.y) < radius + 1024) others.push_back({origin, space_of(*name)});
    }
    std::uniform_real_distribution<double> any(0, 1);
    bool more = false;
    for (int i = 0; i < 24; ++i) {
        const double turn = any(random_) * 2 * std::numbers::pi, away = radius * std::sqrt(any(random_));
        const Vec3 p{at.x + std::cos(turn) * away, at.y + std::sin(turn) * away, 0};
        const std::size_t kind = std::min(static_cast<std::size_t>(any(random_) * static_cast<double>(models.size())), models.size() - 1);
        // Grass may stand under a tree, so the smaller of the two counts.
        if (std::any_of(others.begin(), others.end(), [&](const Other& o) { return std::hypot(o.at.x - p.x, o.at.y - p.y) < std::min(o.space, spaces[kind]) * apart; })) continue;
        const auto z = height_->at(p.x, p.y);
        if (!z) continue;
        if (flat_only_) {
            const auto level = [&](double x, double y) { return height_->at(p.x + x, p.y + y).value_or(*z); };
            if (std::hypot(level(16, 0) - level(-16, 0), level(0, 16) - level(0, -16)) > 32 * 0.85) continue; // about 40 degrees
        }
        copies_.push_back({{std::round(p.x), std::round(p.y), std::round(*z) - 1}, std::floor(any(random_) * 360), std::round((1 + (any(random_) * 2 - 1) * vary) * 100) / 100, kind});
        others.push_back({copies_.back().at, spaces[kind]});
        more = true;
    }
    if (!more) return;
    editor_.live("Scatter models", [&](MapEdit& e) -> Status {
        for (const Copy& c : copies_) {
            const auto made = e.add_entity("misc_model");
            if (!made) return made.error();
            char origin[96], angle[32], scale[32];
            std::snprintf(origin, sizeof origin, "%.10g %.10g %.10g", c.at.x + 0.0, c.at.y + 0.0, c.at.z + 0.0);
            std::snprintf(angle, sizeof angle, "%.10g", c.angle);
            std::snprintf(scale, sizeof scale, "%.4g", c.scale);
            for (const auto& [key, value] : {std::pair<const char*, std::string>{"origin", origin}, {"angle", angle}, {"modelscale", scale}, {model_solid_key, "shape"}, {"model", models[c.model]}}) {
                if (auto s = e.set_key(*made, key, value); !s) return s;
            }
            const ObjectId id = *made;
            if (editor_.active_layer > 0) {
                if (auto s = e.set_layer(std::span(&id, 1), editor_.active_layer); !s) return s;
            }
        }
        return {};
    });
}

std::optional<Vec3> TerrainTool::ground(const PaneInput& pane) const {
    if (pane.view.kind != ViewKind::perspective && pane.view.kind != ViewKind::top) return std::nullopt;
    const Ray ray = pane.view.ray(pane.x, pane.y);
    for (const Hit& hit : editor_.scene().pick(ray)) {
        const SceneObject& object = editor_.scene().objects()[hit.object];
        if (!object.primitive || !object.primitive->patch()) continue;
        const auto at = editor_.document().locate(object.entity);
        if (at.found() && is_terrain(editor_.document().content().entities[at.entity])) return ray.origin + ray.direction * hit.distance;
    }
    return std::nullopt;
}

std::optional<Vec3> TerrainTool::flat_place(const PaneInput& pane) const {
    if (pane.view.kind != ViewKind::perspective && pane.view.kind != ViewKind::top) return std::nullopt;
    const Ray ray = pane.view.ray(pane.x, pane.y);
    const double height = pressed_ ? start_.z : 0;
    Vec3 at = ray.origin;
    if (pane.view.kind == ViewKind::perspective) {
        const double distance = std::abs(ray.direction.z) < 1e-4 ? -1 : (height - ray.origin.z) / ray.direction.z;
        if (distance < 0 || distance > 32768) return std::nullopt;
        at = ray.origin + ray.direction * distance;
    }
    const double grid = std::max(editor_.settings.grid_size, 8.0);
    return Vec3{std::round(at.x / grid) * grid, std::round(at.y / grid) * grid, height};
}

std::string TerrainTool::sky_texture() const {
    if (!editor_.assets) return {};
    std::string best;
    for (const auto& [name, entry] : editor_.assets->shaders.entries()) {
        if (!entry.def.sky || !name.starts_with("textures/")) continue;
        // Any will do, but always the same one, and a real sky before the portal to one.
        const auto rank = [](const std::string& n) { return std::pair(!n.starts_with("textures/skies"), n); };
        if (best.empty() || rank(name) < rank(best)) best = name;
    }
    return best.empty() ? best : best.substr(9);
}

void TerrainTool::stroke(Vec3 at, double seconds) {
    const MapContent& map = editor_.document().content();
    bool refused = false;
    for (const ObjectId id : editor_.touching({{at.x - radius, at.y - radius, -1e6}, {at.x + radius, at.y + radius, 1e6}})) {
        if (work_.contains(id)) continue;
        const auto place = editor_.document().locate(id);
        if (!place.found() || !place.is_primitive()) continue;
        const Entity& entity = map.entities[place.entity];
        const Patch* patch = entity.primitives[place.primitive]->patch();
        if (!patch || !is_terrain(entity)) continue;
        work_[id] = *patch;
        // Ground below its own floor would be out of sight.
        double lowest = -65536;
        for (const PrimitivePtr& p : entity.primitives) {
            if (!p->brush()) continue;
            if (const auto slot = editor_.scene().find(p->id)) lowest = std::max(lowest, editor_.scene().objects()[*slot].bounds.max.z + 1);
        }
        lowest_[id] = lowest;
    }
    if (work_.empty()) return;
    if (mode == GroundMode::paint || mode == GroundMode::erase) {
        for (auto& [id, patch] : work_) {
            if (!paint_blend(patch, at, radius, mode == GroundMode::paint ? editor_.settings.texture : std::string())) refused = true;
        }
    } else {
        SculptBrush brush;
        const bool other = ImGui::GetIO().KeyShift;
        brush.mode = mode == GroundMode::smooth ? SculptMode::smooth : mode == GroundMode::flatten ? SculptMode::flatten : (mode == GroundMode::raise) != other ? SculptMode::raise : SculptMode::lower;
        brush.center = at;
        if (mode == GroundMode::flatten) brush.center.z = level_;
        brush.radius = radius;
        brush.amount = mode == GroundMode::smooth || mode == GroundMode::flatten ? std::min(strength / 128 * 4 * seconds, 1.0) : strength * seconds;
        brush.lowest = -1e9;
        for (const auto& [id, low] : lowest_) brush.lowest = std::max(brush.lowest, low);
        sculpt(work_, brush);
    }
    std::vector<ObjectId> ids;
    for (const auto& [id, patch] : work_) ids.push_back(id);
    editor_.live(mode == GroundMode::paint || mode == GroundMode::erase ? "Paint ground" : "Shape ground", [&](MapEdit& e) {
        if (mode == GroundMode::paint) e.shader(editor_.settings.texture);
        return e.change(ids, [&](Primitive& p) -> Status {
            Patch fresh = work_[p.id];
            for (PatchPoint& point : fresh.points) point.position.z = std::round(point.position.z * 8) / 8; // short numbers in the file
            p.data = std::move(fresh);
            p.raw = {};
            return {};
        });
    });
    if (refused && !refused_) {
        refused_ = true;
        editor_.report(Severity::info, "A part of this ground has " + std::to_string(max_blend + 1) + " textures already, and more do not fit. Erase the paint there first.");
    }
}

void TerrainTool::input(const PaneInput& pane) {
    if (mode == GroundMode::shape) return shape_input(pane);
    const ImGuiIO& io = ImGui::GetIO();
    if (mode == GroundMode::scatter && !pressed_ && pane.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (models.empty()) return editor_.report(Severity::warning, "Choose what to scatter in the Ground window first, such as Trees. Then hold the button on the ground.");
        copies_.clear(), removed_.clear();
        height_ = std::make_unique<GroundHeight>(editor_.document().content());
    }
    if (pane.hovered && !io.KeyAlt && !pressed_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const auto at = mode == GroundMode::create ? flat_place(pane) : ground(pane);
        if (!at) {
            editor_.report(Severity::info, pane.view.kind != ViewKind::perspective && pane.view.kind != ViewKind::top ? "Use the 3D view or the view from above for the ground." : "There is no ground here. Choose New above the map and drag to lay some out.");
            return;
        }
        pressed_ = true;
        refused_ = false;
        pane_ = pane.number;
        start_ = now_ = *at;
        level_ = at->z;
        work_.clear();
        lowest_.clear();
    }
    if (!pressed_ || pane.number != pane_) return;
    const bool down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (mode == GroundMode::create) {
        if (const auto at = flat_place(pane)) now_ = *at;
        if (down) return;
        pressed_ = false;
        TerrainSpec spec;
        spec.x0 = start_.x, spec.y0 = start_.y, spec.x1 = now_.x, spec.y1 = now_.y, spec.z = start_.z;
        // A click makes a good size to begin with.
        if (std::abs(spec.x1 - spec.x0) < spacing || std::abs(spec.y1 - spec.y0) < spacing) spec.x0 = start_.x - 1024, spec.x1 = start_.x + 1024, spec.y0 = start_.y - 1024, spec.y1 = start_.y + 1024;
        spec.spacing = spacing;
        spec.texture = editor_.settings.texture;
        if (sky) spec.sky = sky_texture();
        std::vector<ObjectId> made;
        if (editor_.edit("Add ground", [&](MapEdit& e) -> Status {
                auto ids = add_terrain(editor_.document(), e, spec);
                if (!ids) return ids.error();
                made = std::move(*ids);
                if (editor_.active_layer > 0) return e.set_layer(made, editor_.active_layer);
                return {};
            })) {
            editor_.select({});
            mode = GroundMode::raise;
            if (sky && spec.sky.empty()) editor_.report(Severity::info, "There is no sky texture, so the ground has no sky around it yet. Set up your game folder first, or build a box around it.");
        }
        return;
    }
    if (down) {
        // While the button is down the mouse may leave the ground.
        if (const auto at = ground(pane)) {
            now_ = *at;
            if (mode == GroundMode::scatter) scatter(now_, io.KeyShift);
            else stroke(now_, std::min(io.DeltaTime, 0.05f));
        }
        return;
    }
    pressed_ = false;
    work_.clear();
    height_.reset();
    editor_.finish_live();
}

bool TerrainTool::cancel() {
    if (mode == GroundMode::shape) {
        const bool any = pressed_ || !points_.empty();
        pressed_ = false;
        grabbed_.reset();
        points_.clear(), label_.clear(), error_.clear(), note_.clear();
        return any;
    }
    if (!pressed_) return false;
    pressed_ = false;
    work_.clear();
    height_.reset();
    editor_.cancel_live();
    return true;
}

void TerrainTool::draw(const PaneInput& pane, ImDrawList* list) {
    const ImU32 color = ImGui::GetColorU32(colors::selected);
    if (mode == GroundMode::create) {
        if (!pressed_) return;
        const Vec3 c[4] = {start_, {now_.x, start_.y, start_.z}, now_, {start_.x, now_.y, start_.z}};
        for (std::size_t i = 0; i < 4; ++i) draw_map_line(pane, list, c[i], c[(i + 1) % 4], color, 2);
        return;
    }
    if (mode == GroundMode::shape && !points_.empty()) {
        // The way with its sides, and the points that can be dragged.
        std::vector<Vec3> all = points_;
        if (waiting() && pane.hovered && !pressed_ && !point_under(pane)) if (const auto next = ground(pane)) all.push_back(*next);
        const double half = settings().width / 2;
        if (follows_path(shape)) {
            const std::vector<Vec3> way = smooth_way(all);
            for (std::size_t i = 0; i + 1 < way.size(); ++i) {
                const Vec3 a = way[i] + Vec3{0, 0, 4}, b = way[i + 1] + Vec3{0, 0, 4}, along = normalized(Vec3{b.x - a.x, b.y - a.y, 0}), left = Vec3{-along.y, along.x, 0} * half;
                if (!placed()) draw_map_line(pane, list, a, b, color, 1);
                draw_map_line(pane, list, a + left, b + left, color, 2);
                draw_map_line(pane, list, a - left, b - left, color, 2);
            }
        }
        const float size = ImGui::GetFontSize() * 0.32f;
        const auto closest = pane.hovered ? point_under(pane) : std::nullopt;
        for (std::size_t i = 0; i < points_.size(); ++i) {
            double x = 0, y = 0;
            if (!pane.view.project(points_[i], x, y)) continue;
            const ImVec2 middle{pane.corner.x + static_cast<float>(x), pane.corner.y + static_cast<float>(y)};
            list->AddCircleFilled(middle, closest == i ? size * 1.4f : size, closest == i ? IM_COL32_WHITE : color);
            list->AddCircle(middle, size * 1.4f, IM_COL32(20, 22, 26, 255), 0, 1.5f);
        }
        if (follows_path(shape) || placed()) return;
    }
    if (!pane.hovered && !(pressed_ && pane.number == pane_)) return;
    const auto at = ground(pane);
    if (!at) return;
    const double wide = mode == GroundMode::shape ? settings().width / 2 : radius;
    if (mode == GroundMode::shape && shape == GroundShape::hole && !settings().round) {
        const Vec3 c[4] = {*at + Vec3{-wide, -wide, 4}, *at + Vec3{wide, -wide, 4}, *at + Vec3{wide, wide, 4}, *at + Vec3{-wide, wide, 4}};
        for (std::size_t i = 0; i < 4; ++i) draw_map_line(pane, list, c[i], c[(i + 1) % 4], color, 2);
        return;
    }
    constexpr int steps = 48;
    const auto point = [&](int i, double r) {
        const double a = i * 2 * std::numbers::pi / steps;
        return *at + Vec3{std::cos(a) * r, std::sin(a) * r, 4};
    };
    for (int i = 0; i < steps; ++i) {
        draw_map_line(pane, list, point(i, wide), point(i + 1, wide), color, 2);
        if (mode < GroundMode::paint) draw_map_line(pane, list, point(i, wide / 2), point(i + 1, wide / 2), color, 1);
    }
}

std::string TerrainTool::hint() const {
    if (mode == GroundMode::create) return "Drag on the grid for the size of the ground, or click for a large piece";
    if (mode == GroundMode::shape) {
        if (placed()) return follows_path(shape) ? "Drag its points or change its settings. Click elsewhere to begin another one" : "Change its settings now, or click elsewhere for another one";
        if (!follows_path(shape)) return "Click on the ground where the middle should be";
        if (points_.empty()) return shape == GroundShape::tunnel ? "Click on the ground where the tunnel begins, at the foot of the hill" : "Click on the ground where it begins";
        return points_.size() == 1 ? "Click where it goes next" : "Click further points for bends. Enter or a double click builds it, Escape starts over";
    }
    return std::string(helps[static_cast<std::size_t>(mode)]);
}

void TerrainTool::draw_window(const std::function<void(const std::string&, float)>& draw_texture) {
    const float unit = ImGui::GetFontSize(), gap_x = ImGui::GetStyle().ItemSpacing.x * 0.6f, wide = unit * 17, third = (wide - gap_x * 2) / 3;
    const bool any = std::any_of(editor_.document().content().entities.begin(), editor_.document().content().entities.end(), [](const Entity& e) { return is_terrain(e); });
    int column = 0;
    const auto button = [&](const char* name, const char* help, bool on, float width) {
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
        const bool pressed = ImGui::Button(name, {width, 0});
        if (on) ImGui::PopStyleColor();
        tooltip(help);
        return pressed;
    };
    const auto tool = [&](GroundMode m) {
        if (column++ % 3) ImGui::SameLine(0, gap_x);
        const auto i = static_cast<std::size_t>(m);
        if (button(names[i], helps[i], mode == m, third)) cancel(), mode = m;
    };
    // True while it changes.
    const auto slider = [&](const char* name, double& value, double low, double high, const char* help, const char* format = "%.0f", bool curved = true) {
        auto v = static_cast<float>(value);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(name);
        ImGui::SameLine(unit * 7);
        ImGui::SetNextItemWidth(wide - unit * 7);
        const bool changed = ImGui::SliderFloat((std::string("##") + name).c_str(), &v, static_cast<float>(low), static_cast<float>(high), format, (curved ? ImGuiSliderFlags_Logarithmic : 0) | ImGuiSliderFlags_AlwaysClamp);
        if (changed) value = v;
        tooltip((std::string(help) + " Ctrl+click to type a number.").c_str());
        // While it is dragged the map follows, as long as that is quick.
        return ImGui::IsItemDeactivatedAfterEdit() || (changed && seconds_ < 0.03);
    };
    // Click takes the texture that is chosen in Assets. Dragging one here works too.
    const auto texture = [&](const char* name, std::string& value) {
        bool changed = false;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(name);
        ImGui::SameLine(unit * 7);
        ImGui::PushID(name);
        if (draw_texture) draw_texture(value, ImGui::GetFrameHeight());
        ImGui::PopID();
        tooltip((value + "\nClick to use the texture that is chosen in Assets. Dragging one here works too.").c_str());
        if (ImGui::IsItemClicked() && !editor_.settings.texture.empty()) value = editor_.settings.texture, changed = true;
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(AssetDrag::type)) {
                const std::string_view asset = static_cast<const AssetDrag*>(payload->Data)->name;
                if (asset.starts_with("textures/")) value = std::string(asset.substr(9)), changed = true;
            }
            ImGui::EndDragDropTarget();
        }
        ImGui::SameLine();
        const std::size_t cut = value.rfind('/');
        ImGui::TextDisabled("%s", value.empty() ? "none" : value.c_str() + (cut == std::string::npos ? 0 : cut + 1));
        return changed;
    };

    if (button(names[0], helps[0], mode == GroundMode::create, wide)) cancel(), mode = GroundMode::create;
    if (mode == GroundMode::create) {
        slider("Points every", spacing, 16, 256, "Units between two points that you can move. Smaller gives finer ground, and more work for the game.");
        spacing = std::round(spacing / 8) * 8;
        ImGui::Checkbox("Sky around it", &sky);
        tooltip("Also makes a box of sky, which closes the map.");
        texture("Texture", editor_.settings.texture);
    }
    if (on_landscape && ImGui::Button("Whole landscape...", {wide, 0})) on_landscape();
    tooltip("Hills, a path, water, plants and mountains around it in one step.");
    if (!any) {
        if (mode != GroundMode::create) mode = GroundMode::create;
        ImGui::TextDisabled("Drag on the grid, or click once for a large piece.");
        return;
    }
    ImGui::SeparatorText("Brush");
    for (const GroundMode m : {GroundMode::raise, GroundMode::lower, GroundMode::smooth, GroundMode::flatten, GroundMode::paint, GroundMode::erase}) tool(m);
    if (button(names[8], helps[8], mode == GroundMode::scatter, wide)) {
        cancel(), mode = GroundMode::scatter;
        // Something to begin with.
        if (models.empty() && editor_.assets) {
            for (const Plant& p : plants()) if (p.group == Plant::Group::trees && editor_.assets->vfs->contains(std::string(plant_folder) + p.file + ".md3")) models.push_back(std::string(plant_folder) + p.file + ".md3");
        }
    }
    if (mode != GroundMode::create && mode != GroundMode::shape) {
        slider("Size", radius, 32, 2048, "Of the brush, in units.");
        if (mode < GroundMode::paint) slider("Strength", strength, 8, 1024, "How fast the ground moves.");
        if (mode == GroundMode::paint) texture("Texture", editor_.settings.texture);
        if (mode == GroundMode::scatter) {
            slider("Distance", apart, 0.4, 5, "1 is the usual distance for each kind. Smaller gives a thick forest.", "%.1f x");
            slider("Sizes vary", vary, 0, 0.8, "0 gives all of them the same size.", "%.2f", false);
            ImGui::Checkbox("Not on steep places", &flat_only_);
            // One click takes a whole group. The pictures below turn single kinds on and off.
            const auto path = [](const Plant& p) { return std::string(plant_folder) + p.file + ".md3"; };
            const auto on = [&](const std::string& name) { return std::find(models.begin(), models.end(), name) != models.end(); };
            std::vector<const Plant*> here;
            for (const Plant& p : plants()) if (editor_.assets && editor_.assets->vfs->contains(path(p))) here.push_back(&p);
            column = 0;
            for (const auto group : {Plant::Group::trees, Plant::Group::bushes, Plant::Group::grass, Plant::Group::rocks, Plant::Group::dry, Plant::Group::snow}) {
                std::vector<std::string> all;
                for (const Plant* p : here) if (p->group == group) all.push_back(path(*p));
                if (all.empty()) continue;
                if (column++ % 3) ImGui::SameLine(0, gap_x);
                if (button(to_string(group), "Takes all of these, mixed. Click pictures below to change the mix.", models == all, third)) models = all;
            }
            const float small = (wide - gap_x * 5) / 6;
            column = 0;
            for (const Plant* p : here) {
                if (!draw_model) break;
                const std::string name = path(*p);
                if (column++ % 6) ImGui::SameLine(0, gap_x);
                if (draw_model(name, small, on(name))) {
                    if (on(name)) std::erase(models, name);
                    else models.push_back(name);
                }
                tooltip((std::string(p->name) + "\nClick to add it to the mix or to take it out.").c_str());
            }
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wide);
            if (here.empty()) ImGui::TextDisabled("Set up your game folder to get trees and plants.");
            if (models.empty()) ImGui::TextColored(colors::selected, "Choose a group or some pictures, or a model in Assets.");
            else if (models.size() == 1 && !find_plant(models[0])) ImGui::TextDisabled("%s, from Assets", models[0].c_str());
            else ImGui::TextDisabled("Hold the button on the ground. Shift takes these away.");
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::SeparatorText("Shapes");
    column = 0;
    for (const ShapeInfo& s : shapes) {
        if (column++ % 3) ImGui::SameLine(0, gap_x);
        if (button(s.name, s.help, mode == GroundMode::shape && shape == s.shape, third)) cancel(), mode = GroundMode::shape, shape = s.shape;
    }
    if (mode == GroundMode::shape) {
        const ShapeInfo& what = info(shape);
        GroundSpec& s = settings();
        const bool way = follows_path(shape), walls = shape == GroundShape::tunnel || shape == GroundShape::hole;
        bool changed = slider(what.width, s.width, walls ? 48 : 32, way ? 1024 : 4096, "In units. A player is 36 wide.");
        if (what.height[0]) changed |= slider(what.height, s.height, shape == GroundShape::tunnel ? 80 : 8, shape == GroundShape::tunnel ? 512 : 2048, "In units. A player is 72 high.");
        if (way || shape == GroundShape::plateau) changed |= slider("Soft sides", s.edge, 16, 1024, "How far the slope beside it reaches.");
        if (shape == GroundShape::road) changed |= slider("Evenness", s.even, 0, 1, "0 follows every hill, 1 makes one straight slope from end to end.", "%.2f", false);
        if (shape == GroundShape::tunnel) {
            const float half = (wide - gap_x) / 2;
            if (button("Above the ground", "The floor stays level with the ground. Where there is no hill, a mountain rises over it.", s.above, half)) s.above = true, changed = true;
            ImGui::SameLine(0, gap_x);
            if (button("Below the ground", "The way goes down, and the ground above stays as it is.", !s.above, half)) s.above = false, changed = true;
            if (s.above) {
                changed |= slider("Mountain", s.rock, 48, 1024, "Rock above the ceiling, in units. A hill that is already there stays as it is.");
                changed |= slider("Mountain sides", s.slope, 96, 2048, "How far the sides of the mountain reach. Smaller is steeper.");
                bool rock = !s.rock_paint.empty();
                if (ImGui::Checkbox("Paint the mountain", &rock)) s.rock_paint = rock ? editor_.settings.texture : std::string(), changed = true;
                tooltip("Gives the mountain a texture of its own, such as rock.");
                if (rock) changed |= texture("Mountain rock", s.rock_paint);
                if (ImGui::Button("Another mountain", {wide, 0})) ++s.seed, changed = true;
                tooltip("The same size, with other bumps.");
            } else changed |= slider("Deeper", s.deeper, 0, 512, "How far it goes down in the middle. It goes as deep as it needs to by itself.", "%.0f", false);
        }
        if (walls) {
            changed |= ImGui::Checkbox(shape == GroundShape::tunnel ? "Round ceiling" : "Round", &s.round);
            ImGui::SameLine();
            if (shape == GroundShape::tunnel) changed |= ImGui::Checkbox("Lamps", &s.lamps);
            else {
                ImGui::BeginDisabled(s.round);
                bool lined = s.lined || s.round;
                if (ImGui::Checkbox("Walls and floor", &lined)) s.lined = lined, changed = true;
                ImGui::EndDisabled();
                tooltip("Without them it is only an opening, for a cellar or stairs that you build yourself.");
            }
            if (shape == GroundShape::tunnel || s.round || s.lined) {
                if (s.wall.empty()) s.wall = editor_.solid_texture();
                if (s.floor.empty()) s.floor = editor_.can_be_seen(editor_.settings.floor_texture) ? editor_.settings.floor_texture : s.wall;
                changed |= texture("Walls", s.wall);
                changed |= texture("Floor", s.floor);
            }
        }
        if (shape == GroundShape::rough && ImGui::Button("Other bumps", {wide, 0})) ++s.seed, changed = true;
        if (shape != GroundShape::hole) {
            bool painted = !s.paint.empty();
            if (ImGui::Checkbox(shape == GroundShape::tunnel ? "Paint the way to it" : "Paint it too", &painted)) s.paint = painted ? editor_.settings.texture : std::string(), changed = true;
            tooltip("Gives the ground there another texture, which blends into the one around it.");
            if (painted) {
                changed |= texture("Texture", s.paint);
                changed |= slider("Paint beyond", s.paint_more, 0, 512, "Units that the paint reaches over the sides.", "%.0f", false);
            }
        }
        if (changed) change_placed();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wide);
        if (!error_.empty()) ImGui::TextColored(ImVec4{1, 0.5f, 0.4f, 1}, "%s", error_.c_str());
        else if (placed()) ImGui::TextDisabled("%s", (note_.empty() ? std::string("Built. You can still change everything above.") : note_).c_str());
        ImGui::PopTextWrapPos();
        if (waiting()) {
            ImGui::BeginDisabled(points_.size() < 2);
            if (ImGui::Button("Build it  (Enter)", {(wide - gap_x) * 0.6f, 0})) place();
            ImGui::EndDisabled();
            ImGui::SameLine(0, gap_x);
            if (ImGui::Button("Last point back", {(wide - gap_x) * 0.4f, 0})) points_.pop_back(), error_.clear();
        } else if (points_.empty()) ImGui::TextDisabled("%s", way ? "Click its way on the ground." : "Click its place on the ground.");
    }
    ImGui::SeparatorText("All of the ground");
    slider("Steeper than", steep_, 10, 80, "Degrees, for the button below.", "%.0f", false);
    if (ImGui::Button("Paint steep places", {wide, 0})) {
        std::size_t count = 0;
        if (editor_.edit("Paint steep places", [&](MapEdit& e) -> Status {
                const auto done = paint_steep(editor_.document(), e, steep_, editor_.settings.texture);
                if (!done) return done.error();
                count = *done;
                return {};
            })) editor_.report(Severity::info, count ? "Painted all slopes with " + editor_.settings.texture + "." : "No place is that steep. Choose a smaller number.");
    }
    tooltip("Gives all slopes the texture that is chosen in Assets, such as rock.");
    if (ImGui::Button("Finer", {wide, 0})) {
        if (editor_.edit("Finer ground", [&](MapEdit& e) { return refine_ground(editor_.document(), e); })) editor_.report(Severity::info, "The ground has twice as many points in each direction, so roads and paint get sharper edges.");
    }
    tooltip("Twice as many points in each direction. Roads and paint get sharper edges, and the game has more to draw.");
}

} // namespace spline
