#pragma once
// Every command of the editor in one list. Menus, tooltips, shortcuts and the
// command palette all use it, so an action has one name everywhere.
#include <imgui.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace spline {

struct Action {
    std::string id;    // stays the same between versions, used in the settings
    std::string name;  // as shown
    std::string help;
    ImGuiKeyChord default_keys = 0, keys = 0; // the first are those of the preset
    std::function<void()> run;
    std::function<bool()> enabled; // always, when empty
    std::function<bool()> checked; // for options that are on or off
    bool map_only = false;         // its keys work only while the map has the focus
};

class Actions {
public:
    void add(Action action);
    Action* find(std::string_view id);
    std::vector<Action>& all() { return actions_; }

    void menu_item(std::string_view id);
    bool button(std::string_view id, const char* label); // with name, help and keys in the tooltip
    void run(std::string_view id);
    void run_shortcuts(bool map_focused); // once per frame
    // Other default keys, by action id. The ones that are not named have none if they clash.
    void use_preset(const std::map<std::string, std::string>& keys);

    // Shortcuts as text, only those that differ from the default.
    std::map<std::string, std::string> changed_keys() const;
    void set_changed_keys(const std::map<std::string, std::string>& keys);
    // Another action with the same keys, or null.
    const Action* clash(const Action& action) const;

    void open_palette() { palette_opening_ = true; }
    void draw_palette();
    void draw_shortcut_editor(bool* open, bool& changed);

private:
    std::vector<Action> actions_;
    std::map<std::string, ImGuiKeyChord> own_keys_; // of the SplineEditor preset
    bool palette_opening_ = false;
    char palette_text_[128] = {};
    int palette_row_ = 0;
    std::string rebinding_;
};

// The keys of NetRadiant-custom, for people who are used to them.
const std::map<std::string, std::string>& netradiant_keys();

std::string key_text(ImGuiKeyChord keys); // "Ctrl+S", or nothing
ImGuiKeyChord key_from_text(std::string_view text); // 0 when it is not understood

} // namespace spline
