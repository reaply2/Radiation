#include "ui/outliner.h"

#include "core/platform.h"
#include "ui/theme.h"

#include <algorithm>

namespace spline {
namespace {

// A small button that is on or off. The text is drawn, not an icon font.
bool toggle(const char* id, const char* on, const char* off, bool value, const char* help) {
    ImGui::PushID(id);
    ImGui::PushStyleColor(ImGuiCol_Text, value ? colors::warning : colors::quiet);
    const bool pressed = ImGui::SmallButton(value ? on : off);
    ImGui::PopStyleColor();
    ImGui::PopID();
    tooltip(help);
    return pressed;
}

} // namespace

void Outliner::draw_objects() {
    const MapContent& map = editor_.document().content();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##find", "Search names and values", text_, sizeof text_);
    const std::uint64_t state = editor_.live_active() ? shown_state_ : editor_.document().history().state();
    if (shown_state_ != state || shown_document_ != editor_.document_version || shown_text_ != text_) {
        shown_state_ = state;
        shown_document_ = editor_.document_version;
        shown_text_ = text_;
        shown_.clear();
        const std::string query = ascii_lower(text_);
        for (std::uint32_t i = 0; i < map.entities.size(); ++i) {
            const auto& keys = map.entities[i].keys;
            if (query.empty() || std::any_of(keys.begin(), keys.end(), [&](const KeyValue& kv) { return ascii_lower(kv.value).find(query) != std::string::npos; })) shown_.push_back(i);
        }
    }
    if (ImGui::BeginChild("##list")) {
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(shown_.size()));
        while (clipper.Step()) {
            for (int n = clipper.DisplayStart; n < clipper.DisplayEnd; ++n) {
                const std::uint32_t i = shown_[static_cast<std::size_t>(n)];
                if (i >= map.entities.size()) break;
                const Entity& entity = map.entities[i];
                const ObjectId id = entity.id;
                ImGui::PushID(static_cast<int>(id));
                if (i > 0) {
                    const bool hidden = editor_.object_hidden(id), locked = editor_.object_locked(id);
                    if (toggle("hide", "hidden", "hide", hidden, "Hides it in the editor. The game still has it.")) editor_.set_object_hidden(id, !hidden);
                    ImGui::SameLine();
                    if (toggle("lock", "locked", "lock", locked, "Clicks in the map go through locked things.")) editor_.set_object_locked(id, !locked);
                    ImGui::SameLine();
                }
                std::string name(entity.classname());
                if (i == 0) name = "World";
                for (const char* key : {"targetname", "scriptname"}) {
                    if (const std::string* value = entity.find(key)) {
                        name += "  " + *value;
                        break;
                    }
                }
                if (!entity.primitives.empty()) name += "  (" + std::to_string(entity.primitives.size()) + ")";
                if (ImGui::Selectable(name.c_str(), i > 0 && editor_.selected(id), ImGuiSelectableFlags_AllowDoubleClick) && i > 0) {
                    if (ImGui::GetIO().KeyCtrl) editor_.toggle(id);
                    else editor_.select({id});
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && editor_.on_show) editor_.on_show(id);
                }
                if (i > 0) tooltip("Double-click to look at it.");
                ImGui::PopID();
            }
        }
    }
    ImGui::EndChild();
}

void Outliner::draw_layers() {
    const std::vector<Layer> layers = editor_.document().content().layers;
    if (ImGui::Button("New layer")) {
        int made = 0;
        if (editor_.edit("Add layer", [&](MapEdit& e) -> Status {
                made = e.add_layer("Layer " + std::to_string(std::max<std::size_t>(layers.size(), 1)), {255, 255, 255});
                return {};
            })) editor_.active_layer = made;
    }
    tooltip("Layers sort a large map into parts that can be hidden. NetRadiant reads them too.");
    ImGui::SameLine();
    ImGui::BeginDisabled(editor_.selection().empty() || layers.empty());
    if (ImGui::Button("Put selection in the active layer")) editor_.edit("Change layer", [&](MapEdit& e) { return e.set_layer(editor_.selection(), editor_.active_layer); });
    ImGui::EndDisabled();
    if (layers.empty()) {
        ImGui::TextDisabled("This map has no layers yet.");
        return;
    }
    for (int i = 0; i < static_cast<int>(layers.size()); ++i) {
        ImGui::PushID(i);
        const bool hidden = editor_.layer_hidden(i), locked = editor_.layer_locked(i);
        if (toggle("hide", "hidden", "hide", hidden, "Hides everything in this layer")) editor_.set_layer_hidden(i, !hidden);
        ImGui::SameLine();
        if (toggle("lock", "locked", "lock", locked, "Clicks in the map go through this layer")) editor_.set_layer_locked(i, !locked);
        ImGui::SameLine();
        if (ImGui::RadioButton("##active", editor_.active_layer == i)) editor_.active_layer = i;
        tooltip("New objects go into this layer");
        ImGui::SameLine();
        char name[128];
        std::snprintf(name, sizeof name, "%s", layers[static_cast<std::size_t>(i)].name.c_str());
        ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 7);
        ImGui::InputText("##name", name, sizeof name);
        if (ImGui::IsItemDeactivatedAfterEdit() && name[0]) {
            Layer changed = layers[static_cast<std::size_t>(i)];
            changed.name = name;
            editor_.edit("Rename layer", [&](MapEdit& e) { return e.edit_layer(i, changed); });
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("select")) {
            std::vector<ObjectId> ids;
            for (const Entity& entity : editor_.document().content().entities) {
                if (entity.primitives.empty() && entity.layer == i && &entity != &editor_.document().content().entities[0]) ids.push_back(entity.id);
                for (const PrimitivePtr& p : entity.primitives) {
                    if (p->layer == i) ids.push_back(p->id);
                }
            }
            editor_.select(std::move(ids));
        }
        if (i > 0) {
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) {
                if (editor_.edit("Remove layer", [&](MapEdit& e) { return e.remove_layer(i); })) editor_.active_layer = 0;
            }
            tooltip("Removes the layer. What is in it goes to the first one.");
        }
        ImGui::PopID();
    }
}

void Outliner::draw_groups() {
    ImGui::BeginDisabled(editor_.selection().empty());
    if (ImGui::Button("Group the selection")) editor_.group();
    ImGui::EndDisabled();
    tooltip("Ctrl+click adds things to the selection. Groups are saved with the map.");
    const std::vector<Group> groups = find_groups(editor_.document().content());
    if (groups.empty()) {
        ImGui::TextDisabled("This map has no groups yet.");
        return;
    }
    for (const Group& group : groups) {
        ImGui::PushID(group.name.c_str());
        const bool chosen = !group.parts.empty() && std::all_of(group.parts.begin(), group.parts.end(), [&](ObjectId id) { return editor_.selected(id); });
        if (ImGui::RadioButton("##select", chosen)) editor_.select(group.parts);
        tooltip("Selects it");
        ImGui::SameLine();
        char name[128];
        std::snprintf(name, sizeof name, "%s", group.name.c_str());
        ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 7);
        ImGui::InputText("##name", name, sizeof name);
        if (ImGui::IsItemDeactivatedAfterEdit() && name[0]) editor_.edit("Rename group", [&](MapEdit& e) { return rename_group(e, group.name, name); });
        ImGui::SameLine();
        if (ImGui::SmallButton("look") && editor_.on_show) {
            editor_.on_show(group.parts.front());
            editor_.select(group.parts);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("ungroup")) editor_.ungroup(group.name);
        tooltip("Takes the group apart. Everything in it stays where it is.");
        ImGui::PopID();
    }
}

void Outliner::draw_sets() {
    ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 9);
    ImGui::InputTextWithHint("##name", "Name of a set", set_name_, sizeof set_name_);
    ImGui::SameLine();
    ImGui::BeginDisabled(editor_.selection().empty() || !set_name_[0]);
    if (ImGui::Button("Keep selection")) editor_.selection_sets[set_name_] = editor_.selection();
    ImGui::EndDisabled();
    if (editor_.selection_sets.empty()) ImGui::TextDisabled("Keep a selection here to get it back with one click.\nSets are forgotten when the map is closed.");
    std::string gone;
    for (const auto& [name, ids] : editor_.selection_sets) {
        ImGui::PushID(name.c_str());
        if (ImGui::SmallButton("x")) gone = name;
        ImGui::SameLine();
        if (ImGui::Selectable((name + "  (" + std::to_string(ids.size()) + ")").c_str())) {
            std::vector<ObjectId> found = ids;
            std::erase_if(found, [&](ObjectId id) { return !editor_.document().locate(id).found(); });
            editor_.select(std::move(found));
        }
        ImGui::PopID();
    }
    if (!gone.empty()) editor_.selection_sets.erase(gone);
}

void Outliner::draw() {
    if (!ImGui::BeginTabBar("##tabs")) return;
    if (ImGui::BeginTabItem("Objects")) {
        if (editor_.anything_hidden() && ImGui::SmallButton("Show everything that is hidden")) editor_.show_all();
        draw_objects();
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Groups")) {
        draw_groups();
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Layers")) {
        draw_layers();
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Sets")) {
        draw_sets();
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

void Outliner::draw_history() {
    const UndoStack& history = editor_.document().history();
    ImGui::TextDisabled("Click a step to go back or forward to it.");
    if (ImGui::BeginChild("##steps")) {
        if (ImGui::Selectable("Start", history.position() == 0)) editor_.go_to_step(0);
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(history.size()));
        std::size_t wanted = history.position();
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const auto n = static_cast<std::size_t>(i);
                ImGui::PushID(i);
                const bool undone = n >= history.position();
                if (undone) ImGui::PushStyleColor(ImGuiCol_Text, colors::quiet);
                if (ImGui::Selectable(history.label(n).c_str(), n + 1 == history.position())) wanted = n + 1;
                if (undone) ImGui::PopStyleColor();
                ImGui::PopID();
            }
        }
        if (history_size_ != history.size()) ImGui::SetScrollHereY(1);
        history_size_ = history.size();
        if (wanted != history.position()) editor_.go_to_step(wanted);
    }
    ImGui::EndChild();
}

} // namespace spline
