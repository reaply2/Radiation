#include "ui/inspector.h"

#include "ui/message_text.h"

#include "map/solid.h"
#include "core/platform.h"
#include "ui/theme.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>
#include <set>

namespace spline {
namespace {

bool begin_table(const char* id) { return ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_Resizable); }

void row(const char* name, const std::string& value) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", name);
    ImGui::TableNextColumn();
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(value.c_str());
    ImGui::PopTextWrapPos();
}

double number_of(const std::string& text, double otherwise = 0) {
    double value = otherwise;
    std::from_chars(text.data(), text.data() + text.size(), value);
    return std::isfinite(value) ? value : otherwise;
}

std::string text_of(double v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.6g", v + 0.0);
    return text;
}

// A small round dial for a direction seen from above. East is 0, north is 90.
bool dial(const char* id, double& degrees, float size) {
    const ImVec2 at = ImGui::GetCursorScreenPos(), middle{at.x + size / 2, at.y + size / 2};
    ImGui::InvisibleButton(id, {size, size});
    bool changed = false;
    if (ImGui::IsItemActive()) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        if (std::hypot(mouse.x - middle.x, mouse.y - middle.y) > 2) {
            const double step = ImGui::GetIO().KeyCtrl ? 1 : 15;
            double value = std::atan2(middle.y - mouse.y, mouse.x - middle.x) * 180 / std::numbers::pi;
            value = std::round(value / step) * step;
            if (value < 0) value += 360;
            if (value >= 360) value = 0;
            changed = value != degrees;
            degrees = value;
        }
    }
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->AddCircleFilled(middle, size / 2, ImGui::GetColorU32(ImGuiCol_FrameBg));
    list->AddCircle(middle, size / 2, ImGui::GetColorU32(ImGui::IsItemHovered() ? colors::accent : colors::quiet));
    const double a = degrees * std::numbers::pi / 180;
    const ImVec2 tip{middle.x + static_cast<float>(std::cos(a)) * size * 0.42f, middle.y - static_cast<float>(std::sin(a)) * size * 0.42f};
    list->AddLine(middle, tip, ImGui::GetColorU32(colors::selected), 2.5f);
    list->AddCircleFilled(tip, size * 0.07f, ImGui::GetColorU32(colors::selected));
    tooltip("Drag to turn it. Hold Ctrl for single degrees.");
    return changed;
}

} // namespace

bool Inspector::class_list(bool brushes, std::string& chosen) {
    const float unit = ImGui::GetFontSize();
    if (ImGui::IsWindowAppearing()) {
        class_text_[0] = 0;
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(unit * 20);
    ImGui::InputTextWithHint("##class", "Search", class_text_, sizeof class_text_);
    const std::string query = ascii_lower(class_text_);
    bool done = false;
    if (ImGui::BeginChild("##classes", {unit * 20, unit * 18})) {
        for (const auto& [lower, c] : editor_.catalogue->classes()) {
            if (c.brush != brushes || c.name == "worldspawn" || !c.in(editor_.game()) || lower.find(query) == std::string::npos) continue;
            if (ImGui::Selectable(c.name.c_str())) {
                chosen = c.name;
                done = true;
            }
            if (!c.text.empty()) tooltip(c.text.c_str());
        }
    }
    ImGui::EndChild();
    if (done) ImGui::CloseCurrentPopup();
    return done;
}

bool Inspector::live_field(const char* name, double& value, float speed, const char* format) {
    auto v = static_cast<float>(value);
    const bool changed = ImGui::DragFloat(name, &v, speed, 0, 0, format);
    if (changed) value = v;
    return changed;
}

const Primitive* Inspector::primitive(ObjectId id) const {
    const auto at = editor_.document().locate(id);
    return at.found() && at.is_primitive() ? editor_.document().content().entities[at.entity].primitives[at.primitive].get() : nullptr;
}

void Inspector::summarize() {
    const std::uint64_t state = editor_.document().history().state();
    const bool same = now_.selection == editor_.selection_version && now_.document == editor_.document_version && ((!now_.vehicle && !now_.post) || now_.script == editor_.script.version);
    if (same && (now_.state == state || editor_.live_active())) return;
    now_ = {};
    now_.selection = editor_.selection_version;
    now_.document = editor_.document_version;
    now_.state = state;
    const MapContent& map = editor_.document().content();
    if (editor_.selection().empty() && editor_.faces().empty()) now_.stats = count_objects(map);
    now_.entities = editor_.selected_entities();
    if (!editor_.selection().empty()) now_.site = building_site(editor_.document(), editor_.selection()[0]);
    if (editor_.selection().size() == 1) {
        if (auto found = find_stairs(editor_.document(), editor_.selection()); !found.empty()) now_.stairs = found[0];
        if (auto found = find_fences(editor_.document(), editor_.selection()); !found.empty()) now_.fence = found[0];
    }
    if (!editor_.selection().empty()) now_.vehicle = find_vehicle(map, editor_.selection()[0]);
    if (now_.vehicle) now_.settings = vehicle_settings(*now_.vehicle, editor_.script.graph()), now_.script = editor_.script.version;
    if (!editor_.selection().empty()) {
        if ((now_.post = find_post(editor_.document(), editor_.script.graph(), editor_.selection()[0]))) now_.script = editor_.script.version;
        now_.base = find_base(editor_.document(), editor_.selection()[0]);
        post_name_ = now_.post ? now_.post->spec.name : "", base_name_ = now_.base ? now_.base->name : "";
    }
    std::vector<bool> used(map.shaders.size());

    const auto use = [&](ShaderId shader) { used[shader] = true; };
    for (const FaceRef& f : editor_.faces()) {
        const Primitive* p = primitive(f.brush);
        if (!p || !p->brush() || static_cast<std::size_t>(f.side) >= p->brush()->faces.size()) continue;
        use(p->brush()->faces[static_cast<std::size_t>(f.side)].shader);
        if (now_.faces.size() < 2) now_.faces.push_back(f);
    }
    for (const ObjectId id : primitives_of(map, editor_.document(), editor_.selection())) {
        if (!now_.first) now_.first = id;
        const Primitive* p = primitive(id);
        if (const auto stops = blocks_of(map, *p)) {
            now_.stops = now_.blockers == 0 || now_.stops == stops ? stops : std::nullopt;
            ++now_.blockers;
        }
        if (const Patch* patch = p->patch()) use(patch->shader), now_.patches = true;
        if (const Brush* brush = p->brush()) {
            for (std::size_t i = 0; i < brush->faces.size(); ++i) {
                use(brush->faces[i].shader);
                if (now_.faces.size() < 2) now_.faces.push_back({id, static_cast<int>(i)});
            }
        }
    }
    for (std::size_t i = 0; i < used.size(); ++i) {
        if (used[i]) now_.shaders.push_back(static_cast<ShaderId>(i));
    }
}

// ---- Nothing selected

void Inspector::draw_map() {
    const MapDocument& doc = editor_.document();
    const MapStats& stats = now_.stats;
    ImGui::SeparatorText(editor_.title().c_str());
    if (begin_table("##map")) {
        row("Entities", std::to_string(stats.entities));
        row("Brushes", std::to_string(stats.brushes) + " (" + std::to_string(stats.detail_brushes) + " detail)");
        row("Patches", std::to_string(stats.patches));
        row("Faces", std::to_string(stats.faces));
        row("Textures", std::to_string(editor_.used->size()));
        ImGui::EndTable();
    }
    ImGui::Spacing();
    ImGui::PushTextWrapPos(0);
    ImGui::TextDisabled("Click something in the map to see and change its values.");
    ImGui::PopTextWrapPos();
    if (!doc.content().entities.empty()) draw_entity(doc.content().entities[0].id);
}

// ---- Place and size

void Inspector::draw_placement() {
    const Aabb box = editor_.selection_bounds();
    if (box.empty()) return;
    const bool sized = editor_.has_brushes();
    Vec3 place = box.min, size = box.size();
    if (!sized && editor_.selection().size() == 1) {
        const auto at = editor_.document().locate(editor_.selection()[0]);
        if (at.found() && !at.is_primitive()) place = entity_transform(editor_.document().content().entities[at.entity]).origin;
    }
    const float width = (ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 4.2f) / 3 - ImGui::GetStyle().ItemSpacing.x;
    const auto fields = [&](const char* name, Vec3 value, const auto& change) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", name);
        for (int i = 0; i < 3; ++i) {
            ImGui::SameLine(i == 0 ? ImGui::GetFontSize() * 4.2f : 0);
            ImGui::SetNextItemWidth(width);
            ImGui::PushID(i);
            ImGui::PushID(name);
            double v = std::abs(value[i]) < 1e-6 ? 0 : value[i];
            const bool changed = live_field("##v", v, static_cast<float>(std::max(editor_.settings.grid_size / 8, 0.125)));
            if (ImGui::IsItemActivated()) base_ = value;
            if (changed) change(i, v);
            if (ImGui::IsItemDeactivated() && editor_.live_active()) {
                if (!editor_.finish_live() && !editor_.live_error().empty()) editor_.report(Severity::warning, "This does not work: " + editor_.live_error());
            }
            tooltip(i == 0 ? "X. Drag sideways, or double-click to type." : i == 1 ? "Y. Drag sideways, or double-click to type." : "Z. Drag sideways, or double-click to type.");
            ImGui::PopID();
            ImGui::PopID();
        }
    };
    const std::vector<ObjectId> ids = editor_.selection();
    fields("Place", place, [&](int i, double v) {
        Vec3 offset;
        offset[i] = v - base_[i];
        editor_.live("Move", [&](MapEdit& e) { return offset[i] == 0 ? Status() : e.transform(ids, Transform::move(offset), editor_.settings.texture_lock); });
    });
    if (sized) {
        fields("Size", size, [&](int i, double v) {
            editor_.live("Resize", [&](MapEdit& e) { return resize(editor_.document(), e, ids, i, true, v - base_[i], editor_.settings.texture_lock); });
        });
    }
}

// ---- Entities

void Inspector::draw_key(const EntityClass* known, const std::string& key, const std::string& value) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(key.c_str());
    if (const EntityKey* k = known ? known->key(key) : nullptr) tooltip(k->text.c_str());
    ImGui::TableNextColumn();
    ImGui::PushID(key.c_str());
    const std::string lower = ascii_lower(key);
    const float height = ImGui::GetFrameHeight(), gap = ImGui::GetStyle().ItemInnerSpacing.x;
    float extra = height + gap; // for the remove button
    if (lower == "_color" || lower == "color") {
        Vec3 c{1, 1, 1};
        parse_vector(value, c);
        float rgb[3] = {static_cast<float>(c.x), static_cast<float>(c.y), static_cast<float>(c.z)};
        ImGui::SetNextItemWidth(-extra);
        if (ImGui::ColorEdit3("##color", rgb, ImGuiColorEditFlags_Float)) {
            const std::string text = text_of(std::round(rgb[0] * 1000) / 1000.0) + " " + text_of(std::round(rgb[1] * 1000) / 1000.0) + " " + text_of(std::round(rgb[2] * 1000) / 1000.0);
            const auto ids = editor_.selected_entities();
            editor_.live("Change colour", [&](MapEdit& e) -> Status {
                for (const ObjectId id : ids) {
                    if (auto s = e.set_key(id, key, text); !s) return s;
                }
                return {};
            });
        }
        // The picker is a window of its own, so the end shows only when it no longer has the mouse.
        if (editor_.live_active() && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::GetIO().WantTextInput) editor_.finish_live();
    } else {
        const bool angle = lower == "angle", names = lower.starts_with("target") || lower == "control" || lower.starts_with("control") || lower == "killtarget", model = lower == "model" || lower == "model2", sound = lower == "noise";
        if (angle) {
            double degrees = number_of(value);
            const auto ids = editor_.selected_entities();
            if (dial("##dial", degrees, height * 1.6f)) {
                editor_.live("Turn", [&](MapEdit& e) -> Status {
                    for (const ObjectId id : ids) {
                        if (auto s = e.set_key(id, key, text_of(degrees)); !s) return s;
                    }
                    return {};
                });
            }
            if (ImGui::IsItemDeactivated()) editor_.finish_live();
            ImGui::SameLine();
        }
        if (names || model || sound) extra += height + gap;
        char text[1024];
        std::snprintf(text, sizeof text, "%s", value.c_str());
        ImGui::SetNextItemWidth(-extra);
        if (opened_key_ == key) {
            ImGui::SetKeyboardFocusHere();
            opened_key_.clear();
        }
        ImGui::InputText("##value", text, sizeof text);
        if (ImGui::IsItemDeactivatedAfterEdit() && value != text) editor_.set_key(key, text);
        if (names) {
            ImGui::SameLine(0, gap);
            if (ImGui::ArrowButton("##pick", ImGuiDir_Down)) ImGui::OpenPopup("##names");
            tooltip("Choose one of the names in this map");
            if (ImGui::BeginPopup("##names")) {
                std::set<std::string> all;
                for (const Entity& e : editor_.document().content().entities) {
                    if (const std::string* name = e.find("targetname")) all.insert(*name);
                }
                if (all.empty()) ImGui::TextDisabled("Nothing in this map has a targetname yet.");
                for (const std::string& name : all) {
                    if (ImGui::Selectable(name.c_str(), name == value)) editor_.set_key(key, name);
                }
                ImGui::EndPopup();
            }
        } else if (model || sound) {
            ImGui::SameLine(0, gap);
            const std::string& chosen = browser_.chosen();
            const bool fits = browser_.chosen_kind() == (model ? AssetKind::model : AssetKind::sound) && !chosen.empty();
            if (ImGui::Button("<", {height, height})) {
                if (fits) editor_.set_key(key, chosen);
                else if (model && show_models) show_models();
                else browser_.set_kind(AssetKind::sound);
            }
            tooltip(fits ? ("Use " + chosen).c_str() : "Choose one in Assets below, then press this again.");
        }
    }
    if (lower != "classname") {
        ImGui::SameLine(0, gap);
        if (ImGui::Button("x", {height, height})) editor_.set_key(key, "");
        tooltip("Remove this value");
    }
    // Texts that players read, with their colours.
    if ((lower == "message" || lower == "description" || lower == "track" || lower == "shortname") && value.find('^') != std::string::npos) message_preview(value);
    ImGui::PopID();
}

void Inspector::draw_entity(ObjectId id) {
    const MapDocument& doc = editor_.document();
    const auto at = doc.locate(id);
    if (!at.found() || at.is_primitive()) return;
    // A copy, because each change replaces the entity while this is drawn.
    const std::vector<KeyValue> keys = doc.content().entities[at.entity].keys;
    const std::string classname(doc.content().entities[at.entity].classname());
    const EntityClass* known = editor_.catalogue->find(classname);
    const std::size_t count = now_.entities.size();
    ImGui::SeparatorText(at.entity == 0 ? "World settings" : count > 1 ? (std::to_string(count) + " entities").c_str() : classname.c_str());
    if (known && !known->text.empty() && ImGui::TreeNode("What it does")) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextDisabled("%s", known->text.c_str());
        ImGui::PopTextWrapPos();
        ImGui::TreePop();
    }
    const auto find = [&](std::string_view key) -> const std::string* {
        for (const KeyValue& kv : keys) {
            if (iequals(kv.key, key)) return &kv.value;
        }
        return nullptr;
    };
    // Values mean something else for each kind of entity. One check mark for all
    // of them would, for example, take the teams from what engineers build.
    if (const auto other = [&](ObjectId e) { return !iequals(doc.content().entities[doc.locate(e).entity].classname(), classname); }; std::any_of(now_.entities.begin(), now_.entities.end(), other)) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextDisabled("These are different kinds of things, so their single values are not shown together. Click one of them again in the map, or choose it in the Outliner, to see its own.");
        ImGui::PopTextWrapPos();
        return;
    }
    if (known && std::any_of(known->flags.begin(), known->flags.end(), [](const std::string& f) { return !f.empty(); })) {
        const std::string* text = find("spawnflags");
        const auto flags = static_cast<unsigned>(std::clamp(text ? number_of(*text) : 0, 0.0, 4294967295.0));
        for (std::size_t i = 0; i < known->flags.size(); ++i) {
            if (known->flags[i].empty()) continue;
            bool on = (flags >> i & 1) != 0;
            if (ImGui::Checkbox(known->flags[i].c_str(), &on)) {
                editor_.set_flag(static_cast<int>(i), on);
            }
        }
    }
    if (iequals(classname, "misc_model")) {
        static constexpr std::pair<const char*, const char*> kinds[] = {{"shape", "Fits its shape"}, {"box", "One box"}, {"none", "None, players walk through"}};
        const std::string* now = find(model_solid_key);
        const char* shown = kinds[2].second;
        for (const auto& [value, text] : kinds) {
            if (now && *now == value) shown = text;
        }
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Collision");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##solid", shown)) {
            for (const auto& [value, text] : kinds) {
                if (ImGui::Selectable(text, text == shown)) editor_.set_key(model_solid_key, value);
            }
            ImGui::EndCombo();
        }
        tooltip("What stops players and bullets. The green lines in the 3D view show it. The editor adds the invisible shapes when it compiles, and leaves out leaves and grass.");
    }
    if (begin_table("##keys")) {
        for (const KeyValue& kv : keys) {
            if (kv.key == "classname" && at.entity == 0) continue;
            if (kv.key == model_solid_key && iequals(classname, "misc_model")) continue; // the list above
            draw_key(known, kv.key, kv.value);
        }
        ImGui::EndTable();
    }
    if (ImGui::Button("Add a value...")) ImGui::OpenPopup("##add");
    if (ImGui::BeginPopup("##add")) {
        const float unit = ImGui::GetFontSize();
        const auto add = [&](const std::string& key) {
            // It needs some text, because an empty value removes the key.
            editor_.set_key(key, key == "_color" || key == "color" ? "1 1 1" : "0");
            opened_key_ = key;
            ImGui::CloseCurrentPopup();
        };
        ImGui::SetNextItemWidth(unit * 18);
        const bool enter = ImGui::InputTextWithHint("##new", "Any name", new_key_, sizeof new_key_, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((ImGui::Button("Add") || enter) && new_key_[0]) {
            add(new_key_);
            new_key_[0] = 0;
        }
        std::vector<EntityKey> offered = known ? known->keys : std::vector<EntityKey>();
        for (const char* common : {"targetname", "target", "scriptname", "angle"}) {
            if (at.entity != 0 && !(known && known->key(common))) offered.push_back({common, std::string_view(common) == "scriptname" ? "The name of its block in the map script" : ""});
        }
        if (classname == "light" && !known->key("_color")) offered.push_back({"_color", "Red, green and blue from 0 to 1"});
        for (const EntityKey& k : offered) {
            if (find(k.name)) continue;
            if (ImGui::Selectable(k.name.c_str())) add(k.name);
            ImGui::PushTextWrapPos(unit * 26);
            ImGui::TextDisabled("%s", k.text.substr(0, 160).c_str());
            ImGui::PopTextWrapPos();
        }
        ImGui::EndPopup();
    }
    if (at.entity != 0) {
        ImGui::SameLine();
        if (ImGui::Button("Change class...")) ImGui::OpenPopup("##class");
        if (ImGui::BeginPopup("##class")) {
            std::string chosen;
            if (class_list(!doc.content().entities[at.entity].primitives.empty(), chosen)) editor_.set_key("classname", chosen);
            ImGui::EndPopup();
        }
    }
}

// ---- Surfaces

void Inspector::draw_uv(float side) {
    const std::vector<FaceRef>& faces = now_.faces;
    const Primitive* p = faces.empty() ? nullptr : primitive(faces[0].brush);
    if (!p || !p->brush()) return;
    const Brush& brush = *p->brush();
    const BrushShape shape = build_shape(brush);
    const auto n = static_cast<std::size_t>(faces[0].side);
    if (n >= shape.sides.size() || shape.sides[n].size() < 3) return;
    const std::string& name = editor_.document().content().shaders.name(brush.faces[n].shader);
    const Materials::Material& m = materials_[materials_.find("textures/" + name)];
    const auto outline = texture_outline(brush.faces[n], brush.format, shape.sides[n], editor_.texture_size(name));
    std::array<double, 2> low{1e9, 1e9}, high{-1e9, -1e9};
    for (const auto& point : outline) {
        for (std::size_t i = 0; i < 2; ++i) low[i] = std::min(low[i], point[i]), high[i] = std::max(high[i], point[i]);
    }
    const double span = std::clamp(std::max({high[0] - low[0], high[1] - low[1], 1.0}) * 1.15, 0.1, 64.0);
    const double u0 = (low[0] + high[0]) / 2 - span / 2, v0 = (low[1] + high[1]) / 2 - span / 2;
    const ImVec2 corner = ImGui::GetCursorScreenPos(), end{corner.x + side, corner.y + side};
    ImGui::InvisibleButton("##uv", {side, side});
    tooltip("The side on its texture. Drag to move the texture.");
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->AddRectFilled(corner, end, IM_COL32(20, 22, 26, 255));
    list->AddImage(static_cast<ImTextureID>(m.texture), corner, end, {static_cast<float>(u0), static_cast<float>(v0)}, {static_cast<float>(u0 + span), static_cast<float>(v0 + span)}, IM_COL32(255, 255, 255, 170));
    ImVec2 points[64];
    int count = 0;
    for (const auto& point : outline) {
        if (count < 64) points[count++] = {corner.x + static_cast<float>((point[0] - u0) / span) * side, corner.y + static_cast<float>((point[1] - v0) / span) * side};
    }
    list->PushClipRect(corner, end, true);
    list->AddPolyline(points, count, ImGui::GetColorU32(colors::selected), ImDrawFlags_Closed, 2.5f);
    list->PopClipRect();
    if (ImGui::IsItemActivated()) drag_start_ = ImGui::GetIO().MousePos, base_ = {span, 0, 0};
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2)) {
        const TextureSize size = editor_.texture_size(name);
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const double x = std::round((mouse.x - drag_start_.x) / side * base_.x * size.width), y = std::round((mouse.y - drag_start_.y) / side * base_.x * size.height);
        editor_.live("Move texture", [&](MapEdit& e) {
            return editor_.change_faces(e, [&](Face& f, FaceFormat format, const std::vector<Vec3>& polygon, TextureSize s) { shift_texture(f, format, polygon, s, x, y); });
        });
    }
    if (ImGui::IsItemDeactivated()) editor_.finish_live();
}

void Inspector::draw_base(const FoundBase& found) {
    ImGui::SeparatorText("Team base");
    ImGui::TextDisabled("%d spawn points%s", static_cast<int>(found.points), found.capture ? " for each team, and a flag" : "");
    if (found.capture) return ImGui::TextWrapped("It belongs to whoever took its flag last. Who has it at first is in the script, in the event \"spawn\" of the flag.");
    Builders team = found.axis ? Builders::axis : Builders::allies;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("For the");
    ImGui::SameLine();
    const bool other = draw_builders(team, false);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 11);
    ImGui::InputText("Name for players##base", &base_name_);
    const bool named = ImGui::IsItemDeactivatedAfterEdit() && base_name_ != found.name;
    if (!other && !named) return;
    const ObjectId part = found.parts[0];
    if (!editor_.edit_both(other ? "Change the team" : "Rename the base", [&](MapEdit& e, Graph& g) { return change_base(found, team == Builders::axis, base_name_, editor_.document(), e, *editor_.catalogue, g); })) return;
    if (const auto now = find_base(editor_.document(), part)) editor_.report(Severity::info, "It belongs to the " + std::string(now->axis ? "Axis" : "Allies") + " now, and players read \"" + now->name + "\".");
    editor_.select(found.parts);
}

void Inspector::draw_post(const FoundPost& found) {
    ImGui::SeparatorText(found.spec.kind == PostKind::nest ? "MG42 nest" : "Command post");
    PostSpec spec = found.spec;
    bool changed = draw_post_settings(spec, false);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 11);
    ImGui::InputText("Name for players##post", &post_name_);
    if (ImGui::IsItemDeactivatedAfterEdit() && post_name_ != found.spec.name) spec.name = post_name_, changed = true;
    if (!found.script) {
        ImGui::TextColored(colors::warning, "The script says nothing about it yet.");
        if (ImGui::Button("Make its script")) changed = true;
        tooltip("A copy needs names and a script of its own. This makes both.");
    }
    if (!changed) return;
    std::vector<ObjectId> made;
    if (editor_.edit_both("Change the " + ascii_lower(usual_name(found.spec.kind)), [&](MapEdit& e, Graph& g) -> Status {
            auto result = change_post(found, spec, editor_.document(), e, *editor_.catalogue, g);
            if (!result) return result.error();
            made = std::move(result->objects);
            return {};
        })) editor_.select(made);
}

void Inspector::draw_surfaces() {

    const auto& content = editor_.document().content();
    const std::vector<FaceRef> faces = now_.faces;
    const std::vector<ShaderId>& shaders = now_.shaders;
    const bool patches = now_.patches;
    if (shaders.empty()) return;
    ImGui::SeparatorText(editor_.faces().empty() ? "Textures" : editor_.faces().size() == 1 ? "This side" : (std::to_string(editor_.faces().size()) + " sides").c_str());
    const float unit = ImGui::GetFontSize(), side = unit * 3;
    for (std::size_t i = 0; i < shaders.size() && i < 8; ++i) {
        const std::string name = content.shaders.name(shaders[i]);
        ImGui::PushID(static_cast<int>(i));
        const auto* picture = browser_.thumbnails().get(normalize_asset_name("textures/" + name));
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##texture", {side, side})) editor_.use_texture(name);
        tooltip("Click to paint with this texture.");
        if (picture && picture->texture) ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(picture->texture), at, {at.x + side, at.y + side});
        else ImGui::GetWindowDrawList()->AddRectFilled(at, {at.x + side, at.y + side}, ImGui::GetColorU32(ImGuiCol_FrameBg));
        ImGui::SameLine();
        ImGui::TextUnformatted(name.c_str());
        ImGui::PopID();
    }
    if (shaders.size() > 8) ImGui::TextDisabled("and %zu more", shaders.size() - 8);
    if (ImGui::Button(("Use " + editor_.settings.texture).c_str())) editor_.apply_texture(editor_.settings.texture);
    tooltip("Puts the texture that is chosen in Assets on everything that is selected.");
    if (!ImGui::CollapsingHeader("Fit and align", editor_.faces().empty() ? 0 : ImGuiTreeNodeFlags_DefaultOpen)) return;

    if (ImGui::Button("Fit")) {
        editor_.edit_faces("Fit texture", [&](Face& f, FaceFormat format, const std::vector<Vec3>& p, TextureSize s) { fit_texture(f, format, p, s, repeat_[0], repeat_[1]); },
                           [&](Patch& p, TextureSize) { fit_texture(p, repeat_[0], repeat_[1]); });
    }
    tooltip("Stretches the texture so that it fits this many times.");
    for (int i = 0; i < 2; ++i) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(unit * 3);
        ImGui::PushID(i);
        auto v = static_cast<float>(repeat_[i]);
        if (ImGui::DragFloat("##repeat", &v, 0.05f, 0.05f, 64, "%.4g", ImGuiSliderFlags_AlwaysClamp)) repeat_[i] = v;
        tooltip(i == 0 ? "Times across" : "Times up");
        ImGui::PopID();
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset")) {
        editor_.edit_faces("Reset texture", [&](Face& f, FaceFormat format, const std::vector<Vec3>&, TextureSize s) { reset_texture(f, format, s); }, [&](Patch& p, TextureSize s) { spread_texture(p, s.width / 2, s.height / 2); });
    }
    tooltip("The usual size, straight.");
    const std::pair<const char*, TextureEdge> edges[] = {{"Left", TextureEdge::left}, {"Right", TextureEdge::right}, {"Top", TextureEdge::top}, {"Bottom", TextureEdge::bottom}, {"Middle", TextureEdge::middle}};
    for (const auto& [name, edge] : edges) {
        if (edge != TextureEdge::left) ImGui::SameLine();
        if (ImGui::Button(name)) editor_.edit_faces("Align texture", [&](Face& f, FaceFormat format, const std::vector<Vec3>& p, TextureSize s) { align_texture(f, format, p, s, edge); });
        tooltip("Puts the texture against this edge.");
    }
    const auto turn = [&](const char* name, double degrees) {
        if (ImGui::Button(name)) editor_.edit_faces("Turn texture", [&](Face& f, FaceFormat format, const std::vector<Vec3>& p, TextureSize) { turn_texture(f, format, p, degrees); });
    };
    turn("Turn 90", 90);
    ImGui::SameLine();
    if (ImGui::Button("Mirror across")) editor_.edit_faces("Mirror texture", [&](Face& f, FaceFormat format, const std::vector<Vec3>& p, TextureSize) { scale_texture(f, format, p, -1, 1); });
    ImGui::SameLine();
    if (ImGui::Button("Mirror up")) editor_.edit_faces("Mirror texture", [&](Face& f, FaceFormat format, const std::vector<Vec3>& p, TextureSize) { scale_texture(f, format, p, 1, -1); });

    const std::tuple<const char*, float, const char*> fields[] = {{"Move across", 1.0f, "%.0f pixels"}, {"Move up", 1.0f, "%.0f pixels"}, {"Turn", 0.5f, "%.4g degrees"}, {"Size", 0.5f, "%.4g %%"}};
    bool released = false;
    for (std::size_t i = 0; i < 4; ++i) {
        const auto& [name, speed, format_text] = fields[i];
        ImGui::SetNextItemWidth(unit * 9);
        if (live_field(name, change_[i], speed, format_text)) {
            change_[3] = std::clamp(change_[3], 1.0, 10000.0);
            editor_.live("Change texture", [&](MapEdit& e) {
                return editor_.change_faces(e, [&](Face& f, FaceFormat format, const std::vector<Vec3>& p, TextureSize s) {
                    if (i == 3) scale_texture(f, format, p, change_[3] / 100, change_[3] / 100);
                    else if (i == 2) turn_texture(f, format, p, change_[2]);
                    else shift_texture(f, format, p, s, change_[0], change_[1]);
                });
            });
        }
        released |= ImGui::IsItemDeactivated();
    }
    if (released) {
        editor_.finish_live();
        change_[0] = change_[1] = change_[2] = 0;
        change_[3] = 100;
    }
    if (faces.size() == 1 && ImGui::Button("Copy") && primitive(faces[0].brush)) {
        const Brush& brush = *primitive(faces[0].brush)->brush();
        editor_.copied_face = brush.faces[static_cast<std::size_t>(faces[0].side)];
        editor_.copied_format = brush.format;
        editor_.use_texture(content.shaders.name(editor_.copied_face->shader));
    }
    if (faces.size() == 1) tooltip("Remembers the texture of this side and how it lies.");
    if (editor_.copied_face) {
        const Face from = *editor_.copied_face;
        if (faces.size() == 1) ImGui::SameLine();
        if (ImGui::Button("Paste")) {
            editor_.edit_faces("Paste texture", [&](Face& f, FaceFormat format, const std::vector<Vec3>& p, TextureSize) {
                f.shader = from.shader;
                if (format == editor_.copied_format) set_projection(f, format, texture_projection(from, format), p[0]);
            });
        }
        tooltip("The same texture in the same place, as if it was thrown on both from the same direction.");
        ImGui::SameLine();
        if (ImGui::Button("Wrap around")) {
            editor_.edit_faces("Wrap texture", [&](Face& f, FaceFormat format, const std::vector<Vec3>& p, TextureSize) {
                f.shader = from.shader;
                if (format == editor_.copied_format) wrap_texture(from, f, format, p);
            });
        }
        tooltip("Continues the copied texture around the corner to this side.");
    }
    if (patches) {
        const auto lines = [&](const char* name, bool add, PatchLines which) {
            if (ImGui::Button(name)) {
                const std::vector<ObjectId> ids = editor_.selection();
                editor_.edit(name, [&](MapEdit& e) {
                    return e.change(ids, [&](Primitive& p) -> Status {
                        auto* patch = std::get_if<Patch>(&p.data);
                        return !patch ? Status() : add ? add_lines(*patch, which) : remove_lines(*patch, which);
                    });
                });
            }
        };
        ImGui::SeparatorText("Curve");
        lines("More columns", true, PatchLines::columns);
        ImGui::SameLine();
        lines("Fewer columns", false, PatchLines::columns);
        lines("More rows", true, PatchLines::rows);
        ImGui::SameLine();
        lines("Fewer rows", false, PatchLines::rows);
        const auto extra = [&](const char* name, const char* help, const auto& make) {
            if (ImGui::Button(name)) {
                const auto ids = primitives_of(content, editor_.document(), editor_.selection());
                editor_.edit(name, [&](MapEdit& e) -> Status {
                    for (const ObjectId id : ids) {
                        const auto at = editor_.document().locate(id);
                        const PrimitivePtr p = editor_.document().content().entities[at.entity].primitives[at.primitive];
                        if (!p->patch()) continue;
                        std::vector<std::variant<Brush, Patch, RawBlock>> data;
                        for (Patch& part : make(*p->patch())) data.push_back(std::move(part));
                        const ObjectId owner = editor_.document().content().entities[at.entity].id;
                        if (auto s = e.add_primitives(owner, std::move(data), p->layer); !s) return s.error();
                    }
                    return {};
                });
            }
            tooltip(help);
        };
        extra("Close ends", "Adds flat caps to a pipe or a half round.", [](const Patch& p) { return make_caps(p); });
        ImGui::SameLine();
        extra("Thicken", "Adds the other side and the edges, as thick as the walls of new rooms.", [&](const Patch& p) { return thicken(p, editor_.settings.wall); });
        ImGui::SameLine();
        if (ImGui::Button("Turn inside out")) {
            const std::vector<ObjectId> ids = editor_.selection();
            editor_.edit("Turn inside out", [&](MapEdit& e) {
                return e.change(ids, [](Primitive& p) -> Status {
                    if (auto* patch = std::get_if<Patch>(&p.data)) turn_inside_out(*patch);
                    return {};
                });
            });
        }
        tooltip("Curves can be seen from one side only. This is the other one.");
    }
    draw_uv(std::min(ImGui::GetContentRegionAvail().x, unit * 15));
}

void Inspector::draw_fence(const FoundFence& found) {
    const float unit = ImGui::GetFontSize();
    Fence f = found.fence;
    ImGui::SeparatorText(to_string(f.kind));
    ImGui::PushID("fence");
    const auto apply = [&](const char* what, bool make_new = true) {
        editor_.edit(what, [&](MapEdit& e) { return change_fence(editor_.document(), e, found.entity, f, make_new); });
    };
    if (!found.as_made) {
        ImGui::TextWrapped("Its parts were changed by hand or stretched.");
        if (ImGui::Button("Make it new")) apply("Make the fence new");
        tooltip("New posts and boards along the same line.");
        ImGui::PopID();
        return;
    }
    if (ImGui::Checkbox("Posts fit the size", &f.fit)) apply(f.fit ? "Posts fit the size" : "Posts stay as they are", false);
    tooltip("When you scale it, it gets more posts. Without it, the boards are stretched.");
    if (ImGui::Checkbox("Follow the ground", &f.ground)) apply(f.ground ? "Follow the ground" : "Go straight");
    tooltip("Each post stands on what is below it. Without it, the line goes straight from one corner to the next.");
    if (f.ground) {
        if (ImGui::Button("Fit to the ground again")) apply("Fit the fence to the ground");
        tooltip("After you moved it or changed the ground.");
    }
    for (const FenceKind k : fence_kinds) {
        if (k != FenceKind::fence) ImGui::SameLine();
        if (ImGui::RadioButton(to_string(k), f.kind == k) && f.kind != k) {
            const Fence usual = usual_fence(k);
            f.kind = k, f.height = usual.height, f.spacing = usual.spacing;
            apply("Change the fence");
        }
    }
    const auto number = [&](const char* name, double& value, const char* help, double low = 8, double high = 1024) {
        ImGui::SetNextItemWidth(unit * 6);
        double v = value;
        ImGui::InputDouble(name, &v, 0, 0, "%.6g");
        if (ImGui::IsItemDeactivatedAfterEdit() && std::isfinite(v)) value = std::clamp(v, low, high), apply("Change the fence");
        tooltip(help);
    };
    number("Height", f.height, "Players jump over what is up to about 48 high.");
    number("Posts every", f.spacing, "How far two posts are apart at most.");
    if (f.has_boards()) {
        if (ImGui::Checkbox("Randomize", &f.random)) apply(f.random ? "Randomize the fence" : "Make all boards alike");
        tooltip("Boards of different height and width, and some are missing, so that it looks old and made by hand.");
        if (f.random) {
            number("Heights", f.random_height, "How many units a board can be higher or lower.", 0, most_random_height);
            number("Widths %", f.random_width, "How much wider or narrower a board can be.", 0, most_random_width);
            number("Missing planks %", f.random_missing, "How many of the boards are gone.", 0, most_random_missing);
            if (ImGui::Button("Another one")) f.seed = (f.seed + 1) % 1000000, apply("Randomize the fence again");
            tooltip("The same settings with other boards.");
        }
    }
    ImGui::TextDisabled("%zu posts", found.line.posts.size());
    ImGui::PopID();
}

void Inspector::draw_stairs(const FoundStairs& found) {
    const float unit = ImGui::GetFontSize();
    Stairs s = found.stairs;
    ImGui::SeparatorText(s.spiral ? "Spiral stairs" : "Stairs");
    ImGui::PushID("stairs");
    const auto apply = [&](const char* what, bool make_new) {
        editor_.edit(what, [&](MapEdit& e) { return change_stairs(editor_.document(), e, found.entity, s, make_new); });
    };
    if (!found.as_made) {
        ImGui::TextWrapped("Somebody changed the steps by hand, so they stay as they are when you scale them.");
        if (ImGui::Button("Make the steps new")) apply("Make the steps new", true);
        tooltip("Throws away what was changed by hand.");
        ImGui::PopID();
        return;
    }
    const double rise = s.box.size().z / std::max(found.count, 1);
    if (ImGui::Checkbox("Steps fit the size", &s.fit)) {
        if (s.fit) s = fitted(found);
        apply(s.fit ? "Steps fit the size" : "Steps are stretched", s.fit);
    }
    tooltip("When you make them higher or lower, steps are added or taken away, and a spiral turns on with them. Without it the steps are stretched.");
    if (ImGui::Checkbox("Railing", &s.railing)) apply(s.railing ? "Add a railing" : "Remove the railing", true);
    tooltip("Posts and a handrail that go along with the steps: on both sides, or on the outside of a spiral.");
    ImGui::TextDisabled("%d steps, each %.4g high and %.4g deep", found.count, rise, s.depth() * s.steps() / std::max(found.count, 1));
    if (found.stairs.fit) {
        const auto number = [&](const char* name, double& value, double low, double high, const char* help) {
            // What is typed counts at the end, so that not every digit makes new steps.
            ImGui::SetNextItemWidth(unit * 6);
            double v = value;
            ImGui::InputDouble(name, &v, 0, 0, "%.6g");
            if (ImGui::IsItemDeactivatedAfterEdit() && std::isfinite(v)) value = std::clamp(v, low, high), apply("Change stairs", true);
            tooltip(help);
        };
        number("Highest step", s.step, 1, 64, "How high one step is at most. Players climb at most 18.");
        if (s.spiral) {
            number("Turn in degrees", s.degrees, 45, Stairs::most_degrees, "From the first step to the last. 360 is once around, 720 is twice.");
            number("Width of the middle", s.middle, 0, 4096, "Of the pole, or of the hole when there is none.");
            number("Thickness of a step", s.thickness, 1, 1024, "It is never thinner than one step is high, so that no gap shows.");
            if (ImGui::Checkbox("Pole in the middle", &s.pole)) apply("Change stairs", true);
            if (ImGui::Checkbox("Turns right on the way up", &s.right)) apply("Change stairs", true);
            ImGui::BeginDisabled(s.degrees > 360);
            if (ImGui::Checkbox("Solid below", &s.solid)) apply("Change stairs", true);
            ImGui::EndDisabled();
            tooltip("Every step goes down to the ground. Only for up to one turn.");
        }
    }
    if (rise > 18.01) ImGui::TextColored(colors::warning, "Players cannot climb steps this high.");
    if (const double room = s.headroom(); s.spiral && s.degrees > 360 && room < player_headroom) {
        ImGui::PushTextWrapPos();
        ImGui::TextColored(colors::warning, "Only %.4g units between two turns. Players need %.4g. Make it higher, or turn less.", std::max(room, 0.0), player_headroom);
        ImGui::PopTextWrapPos();
    }
    ImGui::PopID();
}

void Inspector::draw() {
    summarize();
    if (editor_.selection().empty()) {
        if (editor_.faces().empty()) draw_map();
        else draw_surfaces();
        return;
    }
    const MapDocument& doc = editor_.document();
    const std::vector<ObjectId> entities = now_.entities;
    if (editor_.selection().size() == 1) ImGui::SeparatorText(to_text(editor_.selection()[0], doc).c_str());
    else ImGui::SeparatorText((std::to_string(editor_.selection().size()) + " objects").c_str());
    draw_placement();
    if (now_.stairs) draw_stairs(*now_.stairs);
    if (now_.fence) draw_fence(FoundFence(*now_.fence));
    if (now_.blockers > 0 && !now_.post) {
        ImGui::SeparatorText(now_.blockers == 1 ? "Invisible block" : (std::to_string(now_.blockers) + " invisible blocks").c_str());
        ImGui::TextDisabled(now_.stops ? "Stops" : "They stop different things. A click makes them the same.");
        Blocks blocks = now_.stops.value_or(Blocks{});
        ImGui::PushID("blocks");
        if (draw_blocks(blocks, editor_.game())) {
            const std::vector<ObjectId> ids = editor_.selection();
            editor_.edit("Change what it stops", [&](MapEdit& e) { return set_blocks(editor_.document(), e, ids, blocks); });
        }
        ImGui::PopID();
    }
    if (const std::optional<Vehicle> v = now_.vehicle) {
        ImGui::SeparatorText("Vehicle");
        ImGui::TextDisabled("Escorted by the %s", v->allies ? "Allies" : "Axis");
        // The vehicle that this made, or the same one again. Its number changes with its kind.
        const auto change = [&](const char* what, const std::function<Status(const VehicleWork&)>& how) {
            if (!editor_.edit_vehicle(what + (" of " + v->base), how)) return;
            for (const Entity& e : editor_.document().content().entities) {
                const std::string* name = e.find("targetname");
                if (name && e.find("_vehicle") && iequals(*name, v->base)) return editor_.select({e.id});
            }
        };
        if (now_.settings) {
            const VehicleSettings was = *now_.settings;
            VehicleSettings s = was;
            const float unit = ImGui::GetFontSize();
            ImGui::SetNextItemWidth(unit * 10);
            if (ImGui::BeginCombo("Kind##vehicle", v->kind->name)) {
                for (const VehicleKind& k : vehicle_kinds()) if (ImGui::Selectable(k.name, &k == v->kind)) s.kind = k.id;
                ImGui::EndCombo();
            }
            tooltip("Another model on the same way. Its roadblocks, its script and what you added stay.");
            bool damage = s.health > 0;
            if (ImGui::Checkbox("Can be damaged and repaired", &damage)) s.health = damage ? v->kind->health : 0;
            tooltip("Explosives of the other team stop it, and it smokes. An engineer of its own team repairs it with the pliers.");
            if (s.health > 0) {
                ImGui::SetNextItemWidth(unit * 7);
                ImGui::InputInt("Strength", &strength_, 0);
                if (!ImGui::IsItemActive()) {
                    if (ImGui::IsItemDeactivatedAfterEdit() && strength_ > 0) s.health = std::min(strength_, 100000);
                    strength_ = s.health;
                }
                tooltip("How much damage it takes. Dynamite does 400, a panzerfaust 400, a grenade or a satchel 250. The truck of Gold Rush has 1050.");
            }
            if (*v->kind->gun) {
                ImGui::BeginDisabled(s.health == 0);
                ImGui::Checkbox("Players can use its gun", &s.gun);
                ImGui::EndDisabled();
                tooltip(s.health == 0 ? "The game allows this only when the tank can be damaged." : "One player stands in the hatch and shoots with the machine gun. The key for using things gets on and off.");
            }
            if (s.kind != was.kind || s.health != was.health || s.gun != was.gun) {
                const Vehicle whole = *v;
                change("Change the settings", [&](const VehicleWork& w) { return change_vehicle(w, whole, s); });
                return;
            }
        } else ImGui::TextColored(colors::warning, "The script has nothing that lets it drive.");
        if (on_vehicle_add) {
            if (ImGui::Button("Add a roadblock...")) return on_vehicle_add(*v, Tool::roadblock);
            tooltip("Click on the way. The defenders build it there, and it stops the vehicle until the attackers blow it up with dynamite.");
            if (!v->kind->cargo.empty()) {
                ImGui::SameLine();
                if (ImGui::Button(v->crates ? "Move the load..." : "Add gold to steal...")) return on_vehicle_add(*v, Tool::cargo);
                tooltip("The attackers steal it and bring it to the truck, which does not leave without it.");
            }
        }
        for (const Roadblock& b : v->blocks) {
            ImGui::PushID(b.number);
            if (ImGui::Button("Select")) editor_.select(b.objects);
            ImGui::SameLine();
            const bool gone = ImGui::Button("Remove");
            ImGui::SameLine();
            ImGui::Text("%s %d", b.name.c_str(), b.number);
            ImGui::PopID();
            if (!gone) continue;
            const Vehicle whole = *v;
            const int number = b.number;
            change("Remove a roadblock", [&](const VehicleWork& w) { return unblock_vehicle(w, whole, number); });
            return;
        }
        if (now_.settings && !v->blocks.empty() && !v->corners.empty()) {
            const bool fit = ImGui::Button("Fit roadblocks to the way");
            tooltip("Press this after you dragged a roadblock or the vehicle. Each roadblock goes to the nearest place on the way, and the vehicle stops in front of it.");
            if (fit) {
                const Vehicle whole = *v;
                const VehicleSettings s = *now_.settings;
                change("Fit roadblocks to the way", [&](const VehicleWork& w) { return change_vehicle(w, whole, s, whole.corners); });
                return;
            }
        }
        if (v->crates) {
            ImGui::PushID("load");
            if (ImGui::Button("Select")) editor_.select(v->crate_objects);
            ImGui::SameLine();
            const bool gone = ImGui::Button("Remove");
            ImGui::SameLine();
            ImGui::Text("%d x %s to load", v->crates, v->crate_name.c_str());
            ImGui::PopID();
            if (gone) {
                const Vehicle whole = *v;
                change("Remove the load", [&](const VehicleWork& w) { return load_vehicle(w, whole, 0, {}, ""); });
                return;
            }
        }
        if (on_vehicle && ImGui::Button("Change the way...")) on_vehicle(*v);
        tooltip("Drag its points, click the line for a new one, or change its speed. The script follows.");
        ImGui::SameLine();
        if (ImGui::Button("Select all of it")) editor_.select(v->objects);
        tooltip("The vehicle with its parts, its area and its way, to move or delete them together.");
    }
    if (const auto base = now_.base) ImGui::PushID("base"), draw_base(*base), ImGui::PopID();
    if (const auto post = now_.post) ImGui::PushID("post"), draw_post(*post), ImGui::PopID();
    if (const std::optional<BuildingSite> site = now_.site; site && !(now_.post && now_.post->spec.kind == PostKind::command_post)) {
        ImGui::SeparatorText("Engineers build this");
        const auto at = doc.locate(site->built);
        const std::string* flags = at.found() ? doc.content().entities[at.entity].find("spawnflags") : nullptr;
        ImGui::TextDisabled("%s, by the %s", site->name.c_str(), flags && (std::atoi(flags->c_str()) & 8) ? "Allies" : "Axis");
        if (on_site) {
            if (!now_.post && ImGui::Button("Build something else instead...")) on_site(*site, Tools::Site::other_thing);
            if (!now_.post) tooltip("Then click another block or model in the map. The crates, the area and the script stay.");
            if (!site->crates.empty()) {
                if (ImGui::Button("Put the crates elsewhere...")) on_site(*site, Tools::Site::move_crates);
                tooltip("Then click the place. The area where engineers can build moves along.");
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Fit the area")) editor_.edit("Fit the area", [&](MapEdit& e) { return fit_area(e, *site, editor_.extent()); });
        tooltip("Puts it around the crates and around what they build, after you moved something.");
    }
    if (const Primitive* one = primitive(now_.first)) {
        const Primitive& first = *one;
        if (const auto* raw = std::get_if<RawBlock>(&first.data)) ImGui::TextWrapped("This block is kept as it is: %s", raw->reason.c_str());
        if (const Brush* brush = first.brush(); brush && !brush->faces.empty()) {
            bool detail = (brush->faces[0].flags[0] & contents_detail) != 0;
            if (ImGui::Checkbox("Detail", &detail)) editor_.set_detail(detail);
            tooltip("Detail brushes do not block the view for the compiler. Use it for small things, never for outer walls.");
        }
    }
    // Something that is only in the world has no values of its own.
    if (!entities.empty() && doc.locate(entities[0]).entity != 0) {
        if (const auto at = doc.locate(editor_.selection()[0]); at.is_primitive() && ImGui::SmallButton("Select the whole entity")) editor_.select({entities[0]});
        draw_entity(entities[0]);
    }
    draw_surfaces();
}

} // namespace spline
