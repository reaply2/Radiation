#include "ui/viewport.h"

#include "core/platform.h"
#include "ui/theme.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>

namespace spline {
namespace {

constexpr std::pair<DrawMode, std::pair<const char*, const char*>> modes[] = {{DrawMode::textured, {"textured", "Textured"}},
                                                                              {DrawMode::lit, {"lit", "Lit preview"}},
                                                                              {DrawMode::lightmap, {"lightmap", "Compiled light"}},
                                                                              {DrawMode::game, {"game", "As in the game"}},
                                                                              {DrawMode::wireframe, {"wireframe", "Wireframe"}},
                                                                              {DrawMode::flat, {"flat", "Flat colours"}},
                                                                              {DrawMode::overdraw, {"overdraw", "Overdraw"}}};

const char* view_name(const ViewKind kind) {
    switch (kind) {
    case ViewKind::perspective: return "3D";
    case ViewKind::top: return "Top";
    case ViewKind::front: return "Front";
    case ViewKind::side: return "Side";
    }
    return "";
}

void lock_mouse(bool on) {
    if (SDL_Window* window = SDL_GetMouseFocus() ? SDL_GetMouseFocus() : SDL_GetKeyboardFocus()) SDL_SetWindowRelativeMouseMode(window, on);
}

} // namespace

const char* to_string(DrawMode mode) {
    for (const auto& [m, names] : modes) {
        if (m == mode) return names.second;
    }
    return "";
}

const char* draw_mode_id(DrawMode mode) {
    for (const auto& [m, names] : modes) {
        if (m == mode) return names.first;
    }
    return "";
}

DrawMode draw_mode_from(std::string_view id) {
    for (const auto& [m, names] : modes) {
        if (id == names.first) return m;
    }
    return DrawMode::textured;
}

Viewports::Viewports(Editor& editor, MapRenderer& renderer, Materials& materials) : compiled(editor, renderer, materials), editor_(editor), renderer_(renderer), materials_(materials), tools_(editor) {
    panes_[0].perspective = true;
    panes_[1].flat.kind = ViewKind::top;
    panes_[2].flat.kind = ViewKind::front;
    panes_[3].flat.kind = ViewKind::side;
}

DrawOptions Viewports::options(double seconds) const {
    const Settings& s = editor_.settings;
    DrawOptions o;
    o.mode = draw_mode_from(s.view_mode);
    o.edges = s.edges;
    o.grid = s.grid;
    o.grid_size = s.grid_size;
    o.tool_surfaces = s.tool_surfaces;
    o.look_inside = s.look_inside;
    o.entities = s.entities;
    o.overlay = s.show_bots || tools_.tool() == Tool::bots || compiled.portals;
    o.brightness = s.brightness;
    o.seconds = s.animate && !s.calm ? seconds : 0;
    if (o.mode == DrawMode::game) o.tool_surfaces = o.look_inside = false;
    return o;
}

void Viewports::place_props() {
    if (props_scene_ == scene_version_ && props_compiled_ == compiled.version) return;
    props_scene_ = scene_version_, props_compiled_ = compiled.version;
    compiled.place_props();
}

Image Viewports::picture(const View& view, DrawOptions o) {
    ViewTarget target;
    target.resize(view.width, view.height);
    o.grid = o.edges = o.overlay = o.tool_surfaces = false;
    o.look_inside = true;
    renderer_.select({});
    if (o.mode == DrawMode::game) place_props();
    renderer_.draw(editor_.scene(), view, o, materials_, target);
    drawn_selection_ = UINT64_MAX; // comes back with the next picture
    return target.read();
}

void Viewports::frame_all() {
    Aabb box = editor_.scene().bounds();
    const Pane& main = panes_[0];
    camera_.yaw = 45;
    camera_.pitch = -30;
    if (box.empty()) camera_.position = {-420, -420, 380}; // looks at the middle of the grid
    else camera_.frame(box, static_cast<double>(std::max(main.target.width(), 1)) / std::max(main.target.height(), 1));
    if (box.empty()) box = {{-512, -512, -512}, {512, 512, 512}};
    frame_flat(box);
}

void Viewports::frame_flat(const Aabb& box) {
    // A view that was never shown has no size yet.
    for (std::size_t i = 1; i < panes_.size(); ++i) {
        Pane& pane = panes_[i];
        pane.frame.reset();
        if (pane.target.width() > 1) pane.flat.frame(box, pane.target.width(), pane.target.height());
        else pane.frame = box;
    }
}

void Viewports::frame_selection() {
    const Aabb box = editor_.selection_bounds();
    if (box.empty()) return frame_all();
    const Pane& main = panes_[0];
    camera_.frame(box, static_cast<double>(std::max(main.target.width(), 1)) / std::max(main.target.height(), 1));
    frame_flat(box);
}

void Viewports::show(ObjectId object) {
    editor_.select({object});
    frame_selection();
}

void Viewports::look_at(Vec3 place) {
    camera_.position = place - camera_.forward() * 320;
    for (std::size_t i = 1; i < panes_.size(); ++i) panes_[i].flat.center = place;
}

Vec3 Viewports::seen_from_camera(Vec3 way) const {
    // The flat views show X to the right, so that is right there.
    const int quarter = flat_used_ ? 0 : static_cast<int>(std::lround((camera_.yaw - 90) / 90)) & 3;
    for (int i = 0; i < quarter; ++i) way = {-way.y, way.x, way.z};
    return way;
}

void Viewports::right_click(const PaneInput& pane) {
    const Ray ray = pane.view.ray(pane.x, pane.y);
    const auto hits = editor_.visible_hits(ray);
    menu_place_.reset();
    if (!hits.empty() && !pane.flat()) menu_place_ = ray.origin + ray.direction * hits.front().distance;
    // The menu is about what lies under the mouse, unless that is selected already.
    const bool mine = std::any_of(hits.begin(), hits.end(), [&](const Hit& h) {
        const ObjectId id = editor_.scene().objects()[h.object].id;
        return editor_.selected(id) || editor_.selected(editor_.whole(id));
    });
    if (!mine) {
        const auto id = editor_.pick(ray, false, pane.flat());
        editor_.select(id ? std::vector<ObjectId>{*id} : std::vector<ObjectId>{});
    }
    if (on_menu) on_menu();
}

void Viewports::fly(float seconds_passed) {
    const ImGuiIO& io = ImGui::GetIO();
    Settings& s = editor_.settings;
    turned_ += std::abs(look_x_) + std::abs(look_y_);
    camera_.turn(-look_x_ * 0.15 * s.mouse_speed, -look_y_ * 0.15 * s.mouse_speed);
    look_x_ = look_y_ = 0;
    if (io.MouseWheel != 0) s.fly_speed = std::clamp(s.fly_speed * std::pow(1.2, io.MouseWheel), 10.0, 20000.0);
    const auto axis = [](ImGuiKey plus, ImGuiKey minus) { return (ImGui::IsKeyDown(plus) ? 1.0 : 0.0) - (ImGui::IsKeyDown(minus) ? 1.0 : 0.0); };
    Vec3 way = camera_.forward() * axis(ImGuiKey_W, ImGuiKey_S) + camera_.right() * axis(ImGuiKey_D, ImGuiKey_A) + Vec3{0, 0, 1} * axis(ImGuiKey_E, ImGuiKey_Q);
    if (way != Vec3{} || io.MouseWheel != 0) turned_ = 1e9;
    way = normalized(way);
    const double speed = s.fly_speed * (io.KeyShift ? 3 : 1);
    // A long pause must not throw the camera out of the map.
    camera_.position = camera_.position + way * (speed * std::min(seconds_passed, 0.1f));
}

void Viewports::flat_input(Pane& pane, const View& view, double x, double y) {
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0)) pane.flat.pan(io.MouseDelta.x, io.MouseDelta.y);
    if (io.MouseWheel != 0 && ImGui::IsItemHovered()) pane.flat.zoom(std::pow(1.2, -io.MouseWheel), x, y, view.width, view.height);
}

void Viewports::draw_pane(Pane& pane, float width, float height, double seconds, float seconds_passed) {
    const ImGuiIO& io = ImGui::GetIO();
    const int w = std::max(static_cast<int>(width), 1), h = std::max(static_cast<int>(height), 1);
    const bool resized = pane.target.resize(w, h);
    if (pane.frame && w > 1) {
        pane.flat.frame(*pane.frame, w, h);
        pane.frame.reset();
    }
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##view", {static_cast<float>(w), static_cast<float>(h)}, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    const double x = io.MousePos.x - corner.x, y = io.MousePos.y - corner.y;
    const ViewKind kind = pane.perspective ? ViewKind::perspective : pane.flat.kind;

    if (pane.perspective) middle_ = {corner.x + width / 2, corner.y + height / 2}, size_ = {width, height};
    if (pane.perspective) {
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            flying_ = true;
            look_x_ = look_y_ = turned_ = 0;
            lock_mouse(true);
        }
        if (flying_) {
            fly(seconds_passed);
        } else if (hovered && io.MouseWheel != 0) {
            camera_.position = camera_.position + camera_.forward() * (io.MouseWheel * editor_.settings.fly_speed * 0.15);
        }
        if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0)) {
            const double unit = editor_.settings.fly_speed * 0.002;
            camera_.position = camera_.position - camera_.right() * (io.MouseDelta.x * unit) + cross(camera_.right(), camera_.forward()) * (io.MouseDelta.y * unit);
        }
        if (hovered && io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            orbiting_ = true;
            const Aabb box = editor_.selection_bounds();
            const Ray ahead = camera_.view(w, h).ray(w / 2.0, h / 2.0);
            const std::vector<Hit> hits = box.empty() ? editor_.scene().pick(ahead) : std::vector<Hit>();
            orbit_center_ = !box.empty() ? box.center() : ahead.origin + ahead.direction * (hits.empty() ? 512 : hits.front().distance);
        }
        if (orbiting_ && active) camera_.orbit(orbit_center_, -io.MouseDelta.x * 0.3 * editor_.settings.mouse_speed, -io.MouseDelta.y * 0.3 * editor_.settings.mouse_speed);
    } else if (hovered || active) {
        flat_input(pane, pane.flat.view(w, h), x, y);
    }
    if (hovered || active) {
        tools_.view_yaw = camera_.yaw;
    }

    const View view = pane.perspective ? camera_.view(w, h) : pane.flat.view(w, h);
    PaneInput input{view, corner, x, y, hovered, static_cast<int>(&pane - panes_.data())};
    if (hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) flat_used_ = !pane.perspective;
    if (!orbiting_ && !flying_) tools_.input(input);
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) orbiting_ = false;
    if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && (pane.perspective ? turned_ < 6 : io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < 16)) right_click(input);
    if (hovered) {
        hint_ = flying_ ? "W A S D fly, Q E down and up, Shift faster, wheel changes the speed" : tools_.hint(input);
        const Ray ray = view.ray(x, y);
        char text[128];
        if (pane.perspective) {
            const auto hits = flying_ ? std::vector<Hit>() : editor_.scene().pick(ray);
            const Vec3 at = hits.empty() ? view.eye : ray.origin + ray.direction * hits.front().distance;
            std::snprintf(text, sizeof text, "%s %.0f %.0f %.0f", hits.empty() ? "Camera" : "Surface", at.x, at.y, at.z);
        } else {
            const Vec3 at = ray.origin;
            std::snprintf(text, sizeof text, "%s %.1f  %.1f", view_name(kind), dot(at, view.right), dot(at, view.up));
        }
        place_ = text;
    }

    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(AssetDrag::type)) {
            const auto* drag = static_cast<const AssetDrag*>(payload->Data);
            editor_.drop_asset({drag->name, {}, drag->kind}, view.ray(x, y), !pane.perspective);
        }
        ImGui::EndDragDropTarget();
    }

    // Draw again only when something in the picture is different.
    if (drawn_selection_ != editor_.selection_version) {
        std::vector<std::uint32_t> slots;
        for (const ObjectId id : editor_.selection()) {
            if (const auto slot = editor_.scene().find(id)) {
                slots.push_back(*slot);
            } else if (const auto at = editor_.document().locate(id); at.found() && !at.is_primitive()) {
                for (const PrimitivePtr& p : editor_.document().content().entities[at.entity].primitives) {
                    if (const auto part = editor_.scene().find(p->id)) slots.push_back(*part);
                }
            }
        }
        renderer_.select(slots);
        drawn_selection_ = editor_.selection_version;
    }
    DrawOptions o = options(seconds);
    if (pane.perspective && (o.mode == DrawMode::lightmap || compiled.portals)) compiled.look_from(view.eye);
    if (pane.perspective && o.mode == DrawMode::game) place_props();
    if (o.overlay) {
        bool changed = false;
        const bool bots = editor_.settings.show_bots || tools_.tool() == Tool::bots;
        const auto& lines = tools_.bots.lines(changed);
        const std::uint64_t portals = (compiled.portals ? compiled.version * 2 : 0) + (bots ? 1 : 0);
        if (changed || portals != lines_compiled_) {
            lines_compiled_ = portals;
            lines_.clear();
            if (bots) lines_ = lines;
            compiled.add_portals(lines_);
            renderer_.set_overlay(lines_), ++overlay_version_;
        }
    }
    if (!pane.perspective) o.mode = DrawMode::wireframe; // solid surfaces would hide the map
    std::array<double, 23> now{view.eye.x, view.eye.y, view.eye.z, view.forward.x, view.forward.y, view.forward.z, view.center.x, view.center.y, view.center.z, view.scale,
                               static_cast<double>(o.mode), static_cast<double>(o.edges), static_cast<double>(o.grid), o.grid_size, static_cast<double>(o.tool_surfaces), static_cast<double>(o.entities) + (o.look_inside ? 2 : 0), o.seconds,
                               o.brightness, static_cast<double>(scene_version_), static_cast<double>(materials_version_), static_cast<double>(editor_.selection_version), o.overlay ? static_cast<double>(overlay_version_) : -1, o.mode == DrawMode::lightmap || o.mode == DrawMode::game ? static_cast<double>(compiled.version) : 0};
    if (resized || pane.drawn.size() != now.size() || !std::equal(now.begin(), now.end(), pane.drawn.begin())) {
        renderer_.draw(editor_.scene(), view, o, materials_, pane.target);
        pane.drawn.assign(now.begin(), now.end());
    }
    ImDrawList* list = ImGui::GetWindowDrawList();
    const ImVec2 end{corner.x + static_cast<float>(w), corner.y + static_cast<float>(h)};
    list->AddImage(static_cast<ImTextureID>(pane.target.texture()), corner, end, {0, 1}, {1, 0});
    const float unit = ImGui::GetFontSize();
    list->PushClipRect(corner, end, true);
    if (leak_line) {
        const std::vector<Vec3>& line = leak_line();
        for (std::size_t i = 1; i < line.size(); ++i) draw_map_line(input, list, line[i - 1], line[i], ImGui::GetColorU32(colors::bad), unit * 0.22f);
    }
    if (!flying_) tools_.draw(input, list);
    list->PopClipRect();
    list->AddText({corner.x + unit * 0.5f, corner.y + unit * 0.4f}, ImGui::GetColorU32(ImGuiCol_TextDisabled), pane.perspective ? (o.mode == DrawMode::lightmap || compiled.portals || (o.mode == DrawMode::game && !compiled.loaded()) ? to_string(o.mode) + std::string(". ") + compiled.text() : std::string(to_string(o.mode))).c_str() : view_name(kind));
}

void Viewports::draw(double seconds, float seconds_passed) {
    hint_.clear();
    if (flying_ && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
        flying_ = false;
        lock_mouse(false);
        editor_.save_settings_soon(); // the speed may be new
    }
    const ImVec2 room = ImGui::GetContentRegionAvail();
    if (!editor_.settings.four_views) {
        draw_pane(panes_[0], room.x, room.y, seconds, seconds_passed);
        return;
    }
    constexpr float gap = 2;
    const float w = std::floor((room.x - gap) / 2), h = std::floor((room.y - gap) / 2);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    for (std::size_t i = 0; i < panes_.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        draw_pane(panes_[i], w, h, seconds, seconds_passed);
        ImGui::PopID();
        if (i % 2 == 0) ImGui::SameLine();
    }
    ImGui::PopStyleVar();
}

} // namespace spline
