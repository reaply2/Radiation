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

Viewports::Viewports(Editor& editor, MapRenderer& renderer, Materials& materials) : editor_(editor), renderer_(renderer), materials_(materials) {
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
    o.entities = s.entities;
    o.brightness = s.brightness;
    o.seconds = s.animate ? seconds : 0;
    return o;
}

void Viewports::frame_all() {
    const Aabb box = editor_.scene().bounds();
    const Pane& main = panes_[0];
    camera_.yaw = 45;
    camera_.pitch = -30;
    if (box.empty()) camera_.position = {-256, -256, 256};
    else camera_.frame(box, static_cast<double>(std::max(main.target.width(), 1)) / std::max(main.target.height(), 1));
    for (std::size_t i = 1; i < panes_.size(); ++i) panes_[i].flat.frame(box, panes_[i].target.width(), panes_[i].target.height());
}

void Viewports::frame_selection() {
    const Aabb box = editor_.selection_bounds();
    if (box.empty()) return frame_all();
    const Pane& main = panes_[0];
    camera_.frame(box, static_cast<double>(std::max(main.target.width(), 1)) / std::max(main.target.height(), 1));
    for (std::size_t i = 1; i < panes_.size(); ++i) panes_[i].flat.frame(box, panes_[i].target.width(), panes_[i].target.height());
}

void Viewports::show(ObjectId object) {
    editor_.select({object});
    frame_selection();
}

void Viewports::click(const View& view, double x, double y) {
    const bool add = ImGui::GetIO().KeyCtrl;
    const auto hit = editor_.pick(view.ray(x, y), !editor_.settings.tool_surfaces, !editor_.settings.entities, !add, view.kind != ViewKind::perspective);
    if (!hit) {
        if (!add) editor_.select({});
        return;
    }
    const ObjectId id = editor_.scene().objects()[hit->object].id;
    if (add) editor_.toggle(id);
    else editor_.select({id});
}

void Viewports::fly(float seconds_passed) {
    const ImGuiIO& io = ImGui::GetIO();
    Settings& s = editor_.settings;
    camera_.turn(-look_x_ * 0.15 * s.mouse_speed, -look_y_ * 0.15 * s.mouse_speed);
    look_x_ = look_y_ = 0;
    if (io.MouseWheel != 0) s.fly_speed = std::clamp(s.fly_speed * std::pow(1.2, io.MouseWheel), 10.0, 20000.0);
    const auto axis = [](ImGuiKey plus, ImGuiKey minus) { return (ImGui::IsKeyDown(plus) ? 1.0 : 0.0) - (ImGui::IsKeyDown(minus) ? 1.0 : 0.0); };
    Vec3 way = camera_.forward() * axis(ImGuiKey_W, ImGuiKey_S) + camera_.right() * axis(ImGuiKey_D, ImGuiKey_A) + Vec3{0, 0, 1} * axis(ImGuiKey_E, ImGuiKey_Q);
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
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##view", {static_cast<float>(w), static_cast<float>(h)}, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    const double x = io.MousePos.x - corner.x, y = io.MousePos.y - corner.y;
    const ViewKind kind = pane.perspective ? ViewKind::perspective : pane.flat.kind;

    if (pane.perspective) middle_ = {corner.x + width / 2, corner.y + height / 2};
    if (pane.perspective) {
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            flying_ = true;
            look_x_ = look_y_ = 0;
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

    const View view = pane.perspective ? camera_.view(w, h) : pane.flat.view(w, h);
    if (ImGui::IsItemDeactivated()) {
        // A click, not the end of a drag.
        const bool still = io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < 16;
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && still && !orbiting_ && hovered) click(view, x, y);
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) orbiting_ = false;
    }
    if (hovered) {
        hint_ = pane.perspective ? (flying_ ? "W A S D fly, Q E down and up, Shift faster, wheel changes the speed" : "Click selects, click again goes deeper, Ctrl+click adds. Hold the right button to fly, middle pans, Alt+drag orbits")
                                 : "Click selects, Ctrl+click adds. Drag with the right button to move, wheel zooms";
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
    if (!pane.perspective) o.mode = DrawMode::wireframe; // solid surfaces would hide the map
    std::array<double, 21> now{view.eye.x, view.eye.y, view.eye.z, view.forward.x, view.forward.y, view.forward.z, view.center.x, view.center.y, view.center.z, view.scale,
                               static_cast<double>(o.mode), static_cast<double>(o.edges), static_cast<double>(o.grid), o.grid_size, static_cast<double>(o.tool_surfaces), static_cast<double>(o.entities), o.seconds,
                               o.brightness, static_cast<double>(scene_version_), static_cast<double>(materials_version_), static_cast<double>(editor_.selection_version)};
    if (resized || pane.drawn.size() != now.size() || !std::equal(now.begin(), now.end(), pane.drawn.begin())) {
        renderer_.draw(editor_.scene(), view, o, materials_, pane.target);
        pane.drawn.assign(now.begin(), now.end());
    }
    ImDrawList* list = ImGui::GetWindowDrawList();
    const ImVec2 end{corner.x + static_cast<float>(w), corner.y + static_cast<float>(h)};
    list->AddImage(static_cast<ImTextureID>(pane.target.texture()), corner, end, {0, 1}, {1, 0});
    const float unit = ImGui::GetFontSize();
    list->AddText({corner.x + unit * 0.5f, corner.y + unit * 0.4f}, ImGui::GetColorU32(ImGuiCol_TextDisabled), pane.perspective ? to_string(o.mode) : view_name(kind));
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
