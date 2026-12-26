#include "ui/guide.h"

#include "core/platform.h"
#include "map/shapes.h"
#include "ui/theme.h"

#include <algorithm>
#include <set>

namespace spline {
namespace {

struct Step {
    const char *title, *text, *action, *button;
};
constexpr Step steps[] = {
    {"Choose your game folder", "The editor takes textures, models and sounds from there. It never changes anything in it.", "file.games", "Game folders..."},
    {"Build a room", "Press Room, then drag on the grid in the large view. Pull the coloured arrows or a wall to change its size. Fly with the right mouse button and W A S D.", "tool.room", "Room"},
    {"Give it a texture", "Click a texture in Assets, then paint it on a wall with the Paint tool.", "tool.paint", "Paint"},
    {"Put in a light", "Without one the finished map is black. Click where it should be, near the ceiling.", "place.light", "Light"},
    {"Place a start for each team", "Players of each team appear there. Your map needs at least one for the Allies and one for the Axis.", "place.allies", "Allied spawn"},
    {"Add an objective", "Choose a ready-made one, such as documents to steal. It comes with its script, which you can look at and change in the Script window.", "script.objective", "Objective..."},
    {"Save the map", "Its script and waypoints are saved with it.", "file.save", "Save"},
    {"Make waypoints", "Bots need them to find their way. The editor looks where a player can walk.", "bots.generate", "Generate waypoints"},
    {"Play it", "This compiles the map and starts the game in it. Choose the number of bots in the Compile window.", "play.play", "Play"},
};

} // namespace

std::vector<bool> Guide::done() {
    const std::array<std::uint64_t, 4> now{editor_.document_version, editor_.document().history().state(), editor_.bots.version + editor_.script.version, play_.version};
    if (now == seen_ && !known_.empty()) {
        known_[0] = editor_.settings.active() != nullptr;
        known_[6] = !editor_.path().empty();
        return known_;
    }
    seen_ = now;
    const MapContent& map = editor_.document().content();
    const Settings standard;
    std::size_t brushes = 0;
    bool texture = false, light = false, allies = false, axis = false;
    for (std::size_t i = 0; i < map.shaders.size(); ++i) {
        const std::string name = ascii_lower(map.shaders.name(static_cast<ShaderId>(i)));
        texture |= !name.starts_with("common/") && name != "noshader" && name != ascii_lower(standard.texture) && name != ascii_lower(standard.floor_texture) && name != ascii_lower(standard.ceiling_texture);
    }
    for (const Entity& e : map.entities) {
        for (const PrimitivePtr& p : e.primitives) brushes += p->brush() != nullptr;
        light |= iequals(e.classname(), "light");
        allies |= iequals(e.classname(), "team_CTF_bluespawn");
        axis |= iequals(e.classname(), "team_CTF_redspawn");
    }
    known_ = {editor_.settings.active() != nullptr, brushes >= 6, texture, light, allies && axis, !editor_.script.graph().nodes.empty(), !editor_.path().empty(), !editor_.bots.data().nav.points.empty(), play_.game_running() || (play_.result() && play_.mode() != Play::Mode::compile && !play_.result()->bsp.empty())};
    return known_;
}

void Guide::draw() {
    if (!open) return;
    const float unit = ImGui::GetFontSize();
    const ImGuiViewport* screen = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos({screen->WorkPos.x + screen->WorkSize.x * 0.5f, screen->WorkPos.y + unit * 5}, ImGuiCond_FirstUseEver, {0.5f, 0});
    ImGui::SetNextWindowSize({unit * 26, 0});
    if (ImGui::Begin("Your first map", &open, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings)) {
        const std::vector<bool> ready = done();
        const auto next = static_cast<std::size_t>(std::find(ready.begin(), ready.end(), false) - ready.begin());
        for (std::size_t i = 0; i < std::size(steps); ++i) {
            const Step& s = steps[i];
            // Words and not only colours, for everyone who cannot tell those apart.
            ImGui::TextColored(ready[i] ? colors::good : i == next ? colors::selected : colors::quiet, "%d. %s%s", static_cast<int>(i + 1), s.title, ready[i] ? " (done)" : "");
            if (i != next) continue;
            ImGui::Indent(unit);
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted(s.text);
            ImGui::PopTextWrapPos();
            actions_.button(s.action, s.button);
            if (i == 4) ImGui::SameLine(), actions_.button("place.axis", "Axis spawn");
            ImGui::Unindent(unit);
        }
        ImGui::Separator();
        if (next == std::size(steps)) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted("That is a complete map. For others to play it, make one file of it with the orange button Release.");
            ImGui::PopTextWrapPos();
            actions_.button("file.release", "Make a release...");
        } else {
            ImGui::TextDisabled("%s", "The list goes on by itself. Help brings it back.");
        }
    }
    ImGui::End();
}

} // namespace spline
