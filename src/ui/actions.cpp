#include "ui/actions.h"

#include "core/platform.h"
#include "ui/theme.h"

#include <algorithm>

namespace spline {
namespace {

constexpr std::pair<ImGuiKeyChord, const char*> modifiers[] = {{ImGuiMod_Ctrl, "Ctrl+"}, {ImGuiMod_Shift, "Shift+"}, {ImGuiMod_Alt, "Alt+"}};

bool is_modifier(ImGuiKey key) { return key >= ImGuiKey_LeftCtrl && key <= ImGuiKey_RightSuper; }

} // namespace

std::string key_text(ImGuiKeyChord keys) {
    if (!keys) return {};
    std::string text;
    for (const auto& [flag, name] : modifiers) {
        if (keys & flag) text += name;
    }
    return text + ImGui::GetKeyName(static_cast<ImGuiKey>(keys & ~ImGuiMod_Mask_));
}

ImGuiKeyChord key_from_text(std::string_view text) {
    ImGuiKeyChord keys = 0;
    for (const auto& [flag, name] : modifiers) {
        if (text.starts_with(name)) {
            keys |= flag;
            text.remove_prefix(std::string_view(name).size());
        }
    }
    for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key) {
        if (text == ImGui::GetKeyName(static_cast<ImGuiKey>(key))) return keys | key;
    }
    return 0;
}

void Actions::add(Action action) {
    action.keys = action.default_keys;
    own_keys_[action.id] = action.default_keys;
    actions_.push_back(std::move(action));
}

Action* Actions::find(std::string_view id) {
    const auto it = std::find_if(actions_.begin(), actions_.end(), [&](const Action& a) { return a.id == id; });
    IM_ASSERT(it != actions_.end());
    return it == actions_.end() ? nullptr : &*it;
}

void Actions::menu_item(std::string_view id) {
    Action* a = find(id);
    if (!a) return;
    const bool enabled = !a->enabled || a->enabled();
    if (ImGui::MenuItem(a->name.c_str(), key_text(a->keys).c_str(), a->checked && a->checked(), enabled)) a->run();
    if (!a->help.empty()) tooltip(a->help.c_str());
}

bool Actions::button(std::string_view id, const char* label) {
    Action* a = find(id);
    if (!a) return false;
    const bool enabled = !a->enabled || a->enabled(), on = a->checked && a->checked();
    ImGui::BeginDisabled(!enabled);
    if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
    ImGui::PushID(a->id.c_str());
    const bool pressed = ImGui::Button(label);
    ImGui::PopID();
    if (on) ImGui::PopStyleColor();
    ImGui::EndDisabled();
    const std::string keys = key_text(a->keys);
    tooltip((a->name + (keys.empty() ? "" : "  (" + keys + ")") + (a->help.empty() ? "" : "\n" + a->help)).c_str());
    if (pressed) a->run();
    return pressed;
}

void Actions::run(std::string_view id) {
    Action* a = find(id);
    if (a && (!a->enabled || a->enabled())) a->run();
}

void Actions::use_preset(const std::map<std::string, std::string>& keys) {
    std::vector<ImGuiKeyChord> taken;
    for (const auto& [id, text] : keys) taken.push_back(key_from_text(text));
    for (Action& a : actions_) {
        const auto it = keys.find(a.id);
        const ImGuiKeyChord own = own_keys_[a.id];
        a.default_keys = it != keys.end() ? key_from_text(it->second) : std::find(taken.begin(), taken.end(), own) == taken.end() ? own : 0;
    }
}

const std::map<std::string, std::string>& netradiant_keys() {
    // From the GlobalCommands_insert calls in radiant/ of NetRadiant-custom: select.cpp,
    // mainframe.cpp, csg.cpp, grid.cpp, entity.cpp and others.
    static const std::map<std::string, std::string> keys = {
        {"edit.duplicate", "Space"}, {"edit.delete", "Backspace"}, {"edit.invert", "I"}, {"edit.hide", "H"}, {"edit.show_all", "Shift+H"}, {"edit.same_texture", "Ctrl+Shift+A"},
        {"edit.snap", "Ctrl+G"}, {"edit.connect", "Ctrl+K"}, {"edit.carve", "Shift+U"}, {"edit.join", "Ctrl+U"}, {"edit.detail", "Alt+D"}, {"edit.structural", "Alt+S"}, {"edit.fit", "Ctrl+F"},
        {"tool.select", "Q"}, {"tool.rotate", "R"}, {"tool.block", "B"}, {"tool.cut", "X"}, {"tool.points", "V"}, {"tool.paint", "G"},
        {"view.grid", "0"}, {"view.grid_1", "1"}, {"view.grid_2", "2"}, {"view.grid_4", "3"}, {"view.grid_8", "4"}, {"view.grid_16", "5"}, {"view.grid_32", "6"}, {"view.grid_64", "7"}, {"view.grid_128", "8"}, {"view.grid_256", "9"},
        {"view.frame", "Tab"}, {"window.inspector", "N"}, {"window.messages", "O"}, {"window.outliner", "L"}, {"edit.preferences", "P"},
        {"edit.left", "Alt+LeftArrow"}, {"edit.right", "Alt+RightArrow"}, {"edit.up", "Alt+UpArrow"}, {"edit.down", "Alt+DownArrow"}, {"edit.raise", "KeypadAdd"}, {"edit.lower", "KeypadSubtract"},
    };
    return keys;
}

void Actions::run_shortcuts(bool map_focused) {
    if (!rebinding_.empty()) return;
    for (Action& a : actions_) {
        if (!a.keys || (a.map_only && !map_focused)) continue;
        // Plain keys belong to a text field while one is active.
        const ImGuiInputFlags flags = ImGuiInputFlags_RouteGlobal;
        if (ImGui::Shortcut(a.keys, flags) && (!a.enabled || a.enabled())) {
            a.run();
            return;
        }
    }
}

std::map<std::string, std::string> Actions::changed_keys() const {
    std::map<std::string, std::string> out;
    for (const Action& a : actions_) {
        if (a.keys != a.default_keys) out[a.id] = key_text(a.keys);
    }
    return out;
}

void Actions::set_changed_keys(const std::map<std::string, std::string>& keys) {
    for (Action& a : actions_) {
        const auto it = keys.find(a.id);
        a.keys = it == keys.end() ? a.default_keys : key_from_text(it->second);
    }
}

const Action* Actions::clash(const Action& action) const {
    for (const Action& a : actions_) {
        if (&a != &action && a.keys && a.keys == action.keys) return &a;
    }
    return nullptr;
}

void Actions::draw_palette() {
    if (palette_opening_) {
        palette_opening_ = false;
        palette_text_[0] = 0;
        palette_row_ = 0;
        ImGui::OpenPopup("Command palette");
    }
    const ImGuiViewport* screen = ImGui::GetMainViewport();
    const float unit = ImGui::GetFontSize();
    ImGui::SetNextWindowPos({screen->GetCenter().x, screen->Pos.y + screen->Size.y * 0.18f}, ImGuiCond_Always, {0.5f, 0});
    ImGui::SetNextWindowSize({unit * 34, 0});
    if (!ImGui::BeginPopup("Command palette", ImGuiWindowFlags_NoMove)) return;
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputTextWithHint("##find", "Type a command", palette_text_, sizeof palette_text_)) palette_row_ = 0;
    const std::string query = ascii_lower(palette_text_);
    std::vector<Action*> shown;
    for (Action& a : actions_) {
        const std::string name = ascii_lower(a.name);
        bool all = true;
        for (std::size_t at = 0; at < query.size() && all;) {
            const std::size_t end = std::min(query.find(' ', at), query.size());
            all = name.find(query.substr(at, end - at)) != std::string::npos;
            at = end + 1;
        }
        if (all) shown.push_back(&a);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) ++palette_row_;
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) --palette_row_;
    palette_row_ = std::clamp(palette_row_, 0, std::max(0, static_cast<int>(shown.size()) - 1));
    Action* chosen = nullptr;
    if (ImGui::BeginChild("##list", {0, unit * 20})) {
        for (int i = 0; i < static_cast<int>(shown.size()); ++i) {
            Action& a = *shown[static_cast<std::size_t>(i)];
            ImGui::BeginDisabled(a.enabled && !a.enabled());
            if (ImGui::Selectable(a.name.c_str(), i == palette_row_, ImGuiSelectableFlags_SpanAllColumns)) chosen = &a;
            ImGui::EndDisabled();
            if (i == palette_row_ && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
            const std::string keys = key_text(a.keys);
            ImGui::SameLine(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(keys.c_str()).x);
            ImGui::TextDisabled("%s", keys.c_str());
        }
        if (shown.empty()) ImGui::TextDisabled("No command has this name.");
    }
    ImGui::EndChild();
    if (!shown.empty() && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter))) chosen = shown[static_cast<std::size_t>(palette_row_)];
    if (chosen) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (chosen && (!chosen->enabled || chosen->enabled())) chosen->run();
}

void Actions::draw_shortcut_editor(bool* open, bool& changed) {
    const float unit = ImGui::GetFontSize();
    ImGui::SetNextWindowSize({unit * 40, unit * 32}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Keyboard shortcuts", open, ImGuiWindowFlags_NoDocking)) {
        ImGui::TextDisabled("Click a shortcut, then press the new keys. Escape cancels, Backspace removes it.");
        if (ImGui::BeginTable("##keys", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH)) {
            ImGui::TableSetupColumn("Command", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Keys", ImGuiTableColumnFlags_WidthFixed, unit * 11);
            ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, unit * 10);
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableHeadersRow();
            for (Action& a : actions_) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(a.name.c_str());
                ImGui::TableNextColumn();
                ImGui::PushID(a.id.c_str());
                const bool waiting = rebinding_ == a.id;
                const std::string keys = waiting ? "Press keys..." : a.keys ? key_text(a.keys) : "none";
                if (ImGui::Button((keys + "##keys").c_str(), {-1, 0})) rebinding_ = waiting ? "" : a.id;
                if (waiting) {
                    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_GamepadStart; ++k) {
                        const auto key = static_cast<ImGuiKey>(k);
                        if (is_modifier(key) || !ImGui::IsKeyPressed(key, false)) continue;
                        if (key != ImGuiKey_Escape) {
                            a.keys = key == ImGuiKey_Backspace ? 0 : (ImGui::GetIO().KeyMods | key);
                            changed = true;
                        }
                        rebinding_.clear();
                        break;
                    }
                }
                ImGui::TableNextColumn();
                if (a.keys != a.default_keys) {
                    if (ImGui::SmallButton("Default")) {
                        a.keys = a.default_keys;
                        changed = true;
                    }
                    ImGui::SameLine();
                }
                if (const Action* other = clash(a)) ImGui::TextColored(colors::warning, "also %s", other->name.c_str());
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
    ImGui::End();
    if (!*open) rebinding_.clear();
}

} // namespace spline
