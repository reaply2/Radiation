#include "ui/place_panel.h"

#include "core/platform.h"
#include "ui/game_setup.h"
#include "ui/theme.h"
#include "vfs/plants.h"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>

namespace spline {
namespace {

using Names = std::vector<const char*>;
struct TownLook {
    const char* name;
    Names ground, steep, road, path, paved, field, sand, rail;
    std::vector<Names> walls;
    Names roof, tiles, stone, wood, hedge, floor, inside;
    std::vector<PlacePicture> windows, doors;
    std::vector<Plant::Group> plants;
};
// The windows are parts of pictures of whole walls. The numbers cut out the window.
const std::vector<TownLook>& all_looks() {
    using G = Plant::Group;
    static const std::vector<TownLook> all{
        {"European town", {"temperate_sd/grass_dense1", "temperate_sd/master_grass_dirt3"}, {"temperate_sd/rock_grayvar", "temperate_sd/rock_ugly_brown"}, {"town_floor/floor_d01", "temperate_sd/dirt3"}, {"temperate_sd/grass_path1", "temperate_sd/dirt3"}, {"town_floor/floor_d01"}, {"temperate_sd/dirt_m03icmp_brown"}, {"temperate_sd/sand_patchnoise"}, {"temperate_sd/rocky_sand"},
         {{"town_wall/town_c61a"}, {"town_wall/town_c38a"}, {"town_wall/town_c91"}}, {"town_roof/roof_c02", "town_wall/town_c61a"}, {"town_roof/roof_c03a", "town_roof/roof_c02"}, {"town_wall/town_c38a"}, {"town_wood/wood_c01", "wood/wood_m05a_usat"}, {"temperate_sd/grass_dense1"}, {"chateau/floor_c10", "wood/wood_m02"}, {"village_interior/inter_c11_ba", "town_wall/town_c61a"},
         {{"town_window/window_c05a", 0.27, 0.02, 0.76, 0.66}, {"village/villwin_c08dm", 0.32, 0.04, 0.7, 0.68}, {"town_window/shudder_c04", 0, 0, 1, 1}}, {{"chateau/door_c01"}, {"egypt_door_sd/door_c05"}}, {G::trees, G::bushes, G::grass}},
        {"Desert town", {"desert_sd/sand_wave_desert", "desert_sd/sand_patchy"}, {"desert_sd/rock_edged_smooth", "temperate_sd/rock_ugly_brown"}, {"desert_sd/road_dirty_gravel", "desert_sd/sand_dirt_medium"}, {"desert_sd/sand_disturb_desert"}, {"desert_sd/sand_gravels_bright"}, {"desert_sd/sand_dirt_medium"}, {"desert_sd/sand_disturb_desert"}, {"desert_sd/sand_gravels_bright"},
         {{"egypt_walls_sd/stucco01", "tobruk_wall_sd/tobruk_wall_base1"}, {"egypt_walls_sd/stucco02"}, {"egypt_walls_sd/stucco03"}}, {"tobruk_roof_sd/tobruk_roof2", "egypt_walls_sd/stucco02"}, {"tobruk_roof_sd/tobruk_roof2"}, {"egypt_walls_sd/bigblock02", "egypt_walls_sd/stucco02"}, {"egypt_wood_sd/wood_c01", "wood/wood_m05a_usat"}, {"temperate_sd/grass_dense1"}, {"egypt_floor_sd/floor_c06", "egypt_floor_sd/tile_a"}, {"egypt_walls_sd/stucco03", "egypt_walls_sd/stucco02"},
         {{"tobruk_windows_sd/tobruk_shutterbrown", 0, 0, 1, 1}, {"tobruk_windows_sd/tobruk_mwind1", 0.31, 0.1, 0.71, 0.68}}, {{"egypt_door_sd/siwa_door2"}, {"egypt_door_sd/door_c05"}}, {G::dry}},
        {"Snowy town", {"snow_sd/snow_var01", "snow_sd/snow_var01_big"}, {"snow_sd/mxrock4b_snow", "snow_sd/bigrock_rounded_faint"}, {"snow_sd/snow_road01", "snow_sd/snow_path01"}, {"snow_sd/snow_path01"}, {"snow_sd/snow_muddy"}, {"snow_sd/snow_noisy"}, {"snow_sd/snow_var02"}, {"snow_sd/snow_muddy"},
         {{"town_wall/town_c61a"}, {"town_wall/town_c38a"}, {"town_wall/town_c91"}}, {"snow_sd/mroof_snow", "snow_sd/snow_var01"}, {"snow/s_roof_c04dm", "town_roof/roof_c03a"}, {"town_wall/town_c38a"}, {"town_wood/wood_c01", "wood/wood_m05a_usat"}, {"snow_sd/snow_var01"}, {"chateau/floor_c10", "wood/wood_m02"}, {"village_interior/inter_c11_ba", "town_wall/town_c61a"},
         {{"snow/s_window_c05a", 0.27, 0.02, 0.76, 0.66}, {"town_window/shudder_c04", 0, 0, 1, 1}}, {{"chateau/door_c01"}, {"egypt_door_sd/door_c05"}}, {G::snow}},
    };
    return all;
}
ImU32 color_of(PlaceKind k) {
    switch (k) {
    case PlaceKind::building: case PlaceKind::building_part: return IM_COL32(196, 170, 140, 255);
    case PlaceKind::road: case PlaceKind::rail: case PlaceKind::paved: return IM_COL32(150, 150, 155, 255);
    case PlaceKind::water: case PlaceKind::stream: case PlaceKind::coast: return IM_COL32(80, 130, 190, 255);
    case PlaceKind::wood: case PlaceKind::tree: case PlaceKind::tree_row: case PlaceKind::hedge: return IM_COL32(70, 120, 70, 255);
    case PlaceKind::grass: case PlaceKind::field: return IM_COL32(90, 110, 70, 255);
    default: return IM_COL32(130, 120, 100, 255);
    }
}

} // namespace

PlacePanel::PlacePanel(Editor& editor, SDL_Window* window) : editor_(editor), window_(window) {}

const char* PlacePanel::look_name(int n) { return all_looks()[static_cast<std::size_t>(std::clamp(n, 0, looks - 1))].name; }

void PlacePanel::use_look(int number) {
    look = std::clamp(number, 0, looks - 1);
    const TownLook& l = all_looks()[static_cast<std::size_t>(look)];
    const auto is_there = [&](const std::string& name) { return editor_.assets && !name.empty() && !editor_.assets->shaders.picture(*editor_.assets->vfs, "textures/" + name).empty(); };
    const auto there = [&](const Names& names) -> std::string {
        for (const char* n : names) if (is_there(n)) return n;
        return {};
    };
    PlaceLook out;
    out.ground = there(l.ground), out.steep = there(l.steep), out.road = there(l.road), out.path = there(l.path), out.paved = there(l.paved), out.field = there(l.field), out.sand = there(l.sand), out.rail = there(l.rail);
    out.roof = there(l.roof), out.tiles = there(l.tiles), out.stone = there(l.stone), out.wood = there(l.wood), out.hedge = there(l.hedge), out.floor = there(l.floor), out.inside = there(l.inside);
    for (const Names& w : l.walls) if (std::string name = there(w); !name.empty()) out.walls.push_back(std::move(name));
    if (out.ground.empty()) out.ground = editor_.solid_texture();
    if (out.walls.empty()) out.walls = {editor_.solid_texture()};
    for (std::string* s : {&out.roof, &out.stone, &out.wood, &out.floor, &out.inside}) if (s->empty()) *s = out.walls[0];
    for (const PlacePicture& p : l.windows) if (is_there(p.texture)) out.windows.push_back(p);
    for (const PlacePicture& p : l.doors) if (is_there(p.texture)) out.doors.push_back(p);
    out.bed = there({"temperate_sd/master_grass_dirt3", "temperate_sd/dirt3"}); // the water is thin, and mud makes it dark
    out.water = there({"liquids_sd/siwa_water", "liquids_sd/sea_bright_na", "liquids/lake_m01"});
    if (sky) out.sky = sky();
    spec.look = std::move(out);
    spec.plants.clear();
    if (editor_.assets) for (const Plant& p : plants()) {
        const std::string file = std::string(plant_folder) + p.file + ".md3";
        if (std::find(l.plants.begin(), l.plants.end(), p.group) == l.plants.end() || !editor_.assets->vfs->contains(file)) continue;
        spec.plants.push_back({file, p.space, p.group == Plant::Group::grass || p.group == Plant::Group::bushes ? LandPlant::Place::meadow : LandPlant::Place::forest});
    }
}

PlaceFetch PlacePanel::fetch() const {
    PlaceFetch f;
    f.cache = cache.empty() ? editor_.data_folder / "places" : cache, f.get = web;
    return f;
}

void PlacePanel::start(std::string name, std::function<void(Job&)> work) {
    cancel();
    problem_.clear(), hint_.clear(), about_.clear();
    job_ = editor_.jobs.submit(std::move(name), std::move(work));
}
void PlacePanel::cancel() {
    if (job_) job_->cancel();
    job_ = nullptr;
}

void PlacePanel::search(bool only_find) {
    found_.clear();
    if (const auto p = read_coordinates(text)) {
        problem_.clear(), hint_.clear();
        if (only_find) found_ = {{text, *p}};
        else get(*p, text);
        return;
    }
    // The server allows one question per second.
    if (std::chrono::steady_clock::now() - last_search_ < std::chrono::milliseconds(1100)) return;
    last_search_ = std::chrono::steady_clock::now();
    start("Search a place", [this, alive = std::weak_ptr<bool>(alive_), f = fetch(), query = text, folder = executable_path().parent_path() / "data", &jobs = editor_.jobs](Job& job) mutable {
        auto servers = read_place_servers(folder);
        Result<std::vector<PlaceFound>> found = servers ? Result<std::vector<PlaceFound>>(std::vector<PlaceFound>{}) : Result<std::vector<PlaceFound>>(servers.error());
        if (servers) f.servers = *servers, found = search_place(f, text, [&] { return job.cancel_requested(); });
        if (job.cancel_requested()) return;
        jobs.post_to_main([this, alive, found = std::move(found)] {
            if (alive.expired()) return;
            job_ = nullptr;
            if (!found) problem_ = found.error().message, hint_ = found.error().hint;
            else if (found->empty()) problem_ = "nothing with this name was found.", hint_ = "Try the name of the town alone, or coordinates.";
            else found_ = *found;
        });
    });
}

void PlacePanel::get(GeoPoint middle, const std::string& name) {
    has_place_ = true, chosen_ = middle, chosen_name_ = name;
    // Somewhat more than is shown, so that the frame can be moved and turned.
    const double radius = std::min(max_place_radius, std::max(spec.width, spec.depth) / 2 * std::sqrt(2.0) * 1.3 + 40);
    start("Get a place", [this, alive = std::weak_ptr<bool>(alive_), f = fetch(), middle, name, radius, folder = executable_path().parent_path() / "data", &jobs = editor_.jobs](Job& job) mutable {
        auto servers = read_place_servers(folder);
        std::string note;
        Result<PlaceData> made = servers ? Result<PlaceData>(PlaceData{}) : Result<PlaceData>(servers.error());
        if (servers) f.servers = *servers, made = fetch_place(f, middle, radius, name, [&](float p, const char* what) { job.report(p, what); }, [&] { return job.cancel_requested(); }, &note);
        if (job.cancel_requested()) return;
        jobs.post_to_main([this, alive, made = std::move(made), note]() mutable {
            if (alive.expired()) return;
            job_ = nullptr;
            if (!made) { problem_ = made.error().message, hint_ = made.error().hint; return; }
            if (made->things.empty()) problem_ = "OpenStreetMap has nothing at this place, only the ground is shown.";
            set(std::move(*made));
            if (!note.empty()) problem_ = note;
        });
    });
}

void PlacePanel::open_files(const std::vector<std::filesystem::path>& files) {
    if (files.empty()) return;
    start("Read map files", [this, alive = std::weak_ptr<bool>(alive_), files, &jobs = editor_.jobs](Job& job) {
        auto made = read_place_files(files);
        if (job.cancel_requested()) return;
        jobs.post_to_main([this, alive, made = std::move(made)]() mutable {
            if (alive.expired()) return;
            job_ = nullptr;
            if (!made) { problem_ = made.error().message, hint_ = made.error().hint; return; }
            has_place_ = false;
            // A small file fits as a whole.
            if (made->radius > 10) spec.width = spec.depth = std::clamp(std::round(made->radius * 2 / 10) * 10, 60.0, std::floor(max_place_units / spec.scale));
            set(std::move(*made));
        });
    });
}

double PlacePanel::most_metres() const { return std::min(std::floor(max_place_units / spec.scale), 2000.0); }
std::string PlacePanel::problem() const {
    if (problem_.empty()) return {};
    std::string s = problem_ + " " + hint_;
    s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}
void PlacePanel::ask_files() {
    ask_places_to_open(window_, editor_.jobs, editor_.path().parent_path(), [this, alive = std::weak_ptr<bool>(alive_)](std::vector<std::filesystem::path> files) { if (!alive.expired()) open_files(files); });
}

void PlacePanel::set(PlaceData d) {
    problem_.clear(), hint_.clear(), found_.clear();
    spec.east = spec.north = 0;
    drawn_.clear();
    const LocalFrame frame(d.middle);
    for (const PlaceThing& t : d.things) {
        if (t.lines.empty() || t.kind == PlaceKind::tree) continue;
        Drawn one{t.kind, {}, t.width, t.area};
        for (const GeoPoint p : t.lines[0]) one.line.push_back(frame.to_metres(p));
        drawn_.push_back(std::move(one));
    }
    const auto rank = [](PlaceKind k) { return k == PlaceKind::building || k == PlaceKind::building_part ? 3 : k == PlaceKind::road || k == PlaceKind::rail ? 2 : k == PlaceKind::water || k == PlaceKind::stream ? 1 : 0; };
    std::stable_sort(drawn_.begin(), drawn_.end(), [&](const Drawn& a, const Drawn& b) { return rank(a.kind) < rank(b.kind); });
    data = std::make_shared<const PlaceData>(std::move(d));
    if (straight) turn_straight();
    if (on_data) on_data();
}
void PlacePanel::turn_straight() {
    if (data) spec.turn = std::round(straight_turn(*data) * 100) / 100;
}

// The place from above, with the frame of the map in it. Dragging moves the frame.
bool PlacePanel::draw_plan() {
    const float side = ImGui::GetFontSize() * 21;
    const ImVec2 at = ImGui::GetCursorScreenPos(), middle{at.x + side / 2, at.y + side / 2};
    ImGui::InvisibleButton("##plan", {side, side});
    const double reach = std::max(data->radius, std::max(spec.width, spec.depth) * 0.6), size = side / (2 * reach);
    bool changed = false;
    if (ImGui::IsItemActive()) {
        const ImVec2 d = ImGui::GetIO().MouseDelta;
        spec.east = std::clamp(spec.east + d.x / size, -reach, reach), spec.north = std::clamp(spec.north - d.y / size, -reach, reach);
    }
    changed = ImGui::IsItemDeactivated();
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    tooltip("The place from above, north is up. Drag to choose what comes into the map.");
    ImDrawList& list = *ImGui::GetWindowDrawList();
    const auto screen = [&](GeoXY m) { return ImVec2{middle.x + static_cast<float>(m.x * size), middle.y - static_cast<float>(m.y * size)}; };
    list.PushClipRect(at, {at.x + side, at.y + side}, true);
    list.AddRectFilled(at, {at.x + side, at.y + side}, IM_COL32(38, 42, 38, 255));
    std::size_t points = 0;
    for (const Drawn& d : drawn_) {
        if ((points += d.line.size()) > 60000) break; // enough for a picture of this size
        list.PathClear();
        for (const GeoXY m : d.line) list.PathLineTo(screen(m));
        if (d.area) list.PathFillConcave(color_of(d.kind));
        else list.PathStroke(color_of(d.kind), ImDrawFlags_None, std::max(1.0f, static_cast<float>(d.width * size)));
    }
    const double c = std::cos(-spec.turn * 3.14159265358979 / 180), s = std::sin(-spec.turn * 3.14159265358979 / 180);
    ImVec2 corner[4];
    for (int i = 0; i < 4; ++i) {
        const double x = (i == 0 || i == 3 ? -0.5 : 0.5) * spec.width, y = (i < 2 ? 0.5 : -0.5) * spec.depth;
        corner[i] = screen({spec.east + x * c - y * s, spec.north + x * s + y * c});
    }
    list.AddPolyline(corner, 4, ImGui::GetColorU32(colors::accent), ImDrawFlags_Closed, 2.0f);
    list.AddCircleFilled({(corner[0].x + corner[1].x) / 2, (corner[0].y + corner[1].y) / 2}, 4, ImGui::GetColorU32(colors::accent)); // the north of the map
    list.PopClipRect();
    if (data->from_osm) ImGui::TextDisabled("Map data: (c) OpenStreetMap contributors");
    return changed;
}

bool PlacePanel::draw(const std::function<bool(const char*, double&, double, double, const char*, const char*, bool)>& slider) {
    const float unit = ImGui::GetFontSize();
    bool changed = false;
    ImGui::TextUnformatted("Builds a real place: its hills, houses, streets, water and trees, in their true size.");
    ImGui::SetNextItemWidth(unit * 15);
    const bool enter = ImGui::InputTextWithHint("##place", "Town, street or 49.305, -1.243", &text, ImGuiInputTextFlags_EnterReturnsTrue);
    tooltip("A name, coordinates, or a link from a map on the internet.");
    ImGui::SameLine();
    ImGui::BeginDisabled(busy() || text.empty());
    if (ImGui::Button("Search", {unit * 5.4f, 0}) || (enter && !busy() && !text.empty())) search();
    ImGui::EndDisabled();
    tooltip("Asks OpenStreetMap for the place. Afterwards the map comes from there too, and the heights from the free Terrain Tiles on Amazon. Only the place is sent.");
    for (std::size_t i = 0; i < found_.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Selectable(found_[i].name.c_str(), false, ImGuiSelectableFlags_None, {unit * 21, 0})) {
            const PlaceFound chosen = found_[i];
            ImGui::PopID();
            get(chosen.at, chosen.name);
            break;
        }
        ImGui::PopID();
    }
    ImGui::BeginDisabled(busy());
    if (ImGui::Button("Files from QGIS...", {unit * 10, 0})) ask_files();
    ImGui::EndDisabled();
    tooltip("Layers that you saved in QGIS: .geojson for houses, roads and water, and .tif or .asc for heights. Choose several at once.");
    if (on_world) {
        ImGui::SameLine();
        if (ImGui::Button("World map...", {unit * 10, 0})) on_world(data ? LocalFrame(data->middle).to_degrees({spec.east, spec.north}) : GeoPoint{1000, 0});
        tooltip("Opens the tab World, where you move freely over the Earth and choose the place on the map.");
    }
    if (has_place_ && data) {
        ImGui::BeginDisabled(busy());
        if (ImGui::Button("Get it again", {unit * 10, 0})) get(LocalFrame(data->middle).to_degrees({spec.east, spec.north}), chosen_name_);
        ImGui::EndDisabled();
        tooltip("Gets the place around the middle of the frame, for the size below. Needed after you chose a much larger size.");
    }
    if (job_) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(job_->message().empty() ? "One moment..." : (job_->message() + "...").c_str());
        ImGui::SameLine();
        if (ImGui::Button("Stop", {unit * 5.4f, 0})) cancel();
    }
    if (!problem_.empty()) ImGui::TextColored(colors::warning, "%c%s %s", static_cast<char>(std::toupper(static_cast<unsigned char>(problem_[0]))), problem_.c_str() + 1, hint_.c_str());

    ImGui::SeparatorText("Size");
    changed |= slider("Metres wide", spec.width, least_metres, most_metres(), "From one side of the map to the other in the real world. 300 suits a normal match.", "%.0f m", true);
    changed |= slider("Metres long", spec.depth, least_metres, most_metres(), "The other side of the map, from north to south when it is not turned.", "%.0f m", true);
    spec.width = std::min(spec.width, most_metres()), spec.depth = std::min(spec.depth, most_metres());
    double percent = spec.scale / 39.37 * 100;
    if (slider("Real size", percent, 25, 150, "100 is the true size, where a player is as large as a person. Less makes long streets shorter to walk.", "%.0f %%", false)) changed = true;
    spec.scale = percent / 100 * 39.37;
    ImGui::TextDisabled("%.0f x %.0f units", spec.width * spec.scale, spec.depth * spec.scale);
    if (!data) return false;
    if (has_place_ && std::hypot(spec.east, spec.north) + std::max(spec.width, spec.depth) / 2 * 1.2 > data->radius && data->radius < max_place_radius) ImGui::TextColored(colors::warning, "The frame reaches beyond what is there. Click \"Get it again\".");

    changed |= draw_plan();
    if (ImGui::Checkbox("Houses along the grid", &straight)) {
        if (straight) turn_straight(); else spec.turn = 0;
        changed = true;
    }
    tooltip("Turns the whole place so that most walls lie on the lines of the grid. That is easier to build on and faster in the game. Without it, north is up.");
    if (slider("Turn", spec.turn, -180, 180, "Degrees.", "%.1f", false)) straight = false, changed = true;

    for (int i = 0; i < looks; ++i) {
        if (i) ImGui::SameLine();
        if (ImGui::RadioButton(look_name(i), look == i)) use_look(i), changed = true;
    }
    if (ImGui::CollapsingHeader("Ground")) {
        changed |= slider("Height", spec.relief, 0, 3, "1 is true, 0 is flat, 2 is twice as steep.", "%.2f", false);
        changed |= slider("Smooth", spec.smooth, 0, 60, "Evens out bumps over this many metres. The free heights are rough. With a good GeoTIFF, 0 is best.", "%.0f m", false);
        double step = place_spacing(spec);
        if (slider("Fineness", step, 48, 512, "Units between the points of the ground. Fewer make sharper edges of streets, and a slower map.", "%.0f", true)) spec.spacing = step, changed = true;
        changed |= ImGui::Checkbox("Streets", &spec.roads);
        ImGui::SameLine(unit * 7);
        changed |= ImGui::Checkbox("Water", &spec.water);
        ImGui::SameLine(unit * 14);
        changed |= ImGui::Checkbox("Walls, hedges", &spec.barriers);
    }
    if (ImGui::CollapsingHeader("Buildings")) {
        changed |= ImGui::Checkbox("Buildings", &spec.buildings);
        ImGui::SameLine(unit * 7);
        changed |= ImGui::Checkbox("Windows", &spec.windows);
        ImGui::SameLine(unit * 14);
        changed |= ImGui::Checkbox("Pitched roofs", &spec.pitched);
        tooltip("For small houses of which the map does not know the roof.");
        double open = spec.open, count = spec.most;
        if (slider("To walk into", open, 0, 40, "So many buildings beside the middle get a door, windows, a room and a lamp.", "%.0f", false)) changed = true;
        spec.open = static_cast<int>(std::lround(open));
        changed |= slider("Floors", spec.storeys, 1, 12, "Of buildings whose height the map does not know.", "%.0f", false);
        changed |= slider("Floor height", spec.storey, 2.4, 6, "Metres. More makes room for fights inside.", "%.1f m", false);
        changed |= slider("Tidy walls", spec.tidy, 0, 3, "Leaves out corners that are smaller than this. More makes simpler shapes.", "%.1f m", false);
        if (slider("At most", count, 10, 2000, "So many buildings, those near the middle first.", "%.0f", true)) changed = true;
        spec.most = static_cast<int>(std::lround(count));
    }
    if (ImGui::CollapsingHeader("Plants")) changed |= slider("Woods and parks", spec.growth, 0, 1, "0 for none, 1 for dense woods. Single trees of the map always come.", "%.2f", false);
    return changed;
}

std::string PlacePanel::note(const PlaceResult& r, double seconds) const {
    std::string s = std::to_string(r.buildings) + " buildings, " + std::to_string(r.trees) + " plants, " + (r.bridges ? std::to_string(r.bridges) + (r.bridges == 1 ? " bridge, " : " bridges, ") : "") + std::to_string(r.brushes) + " blocks";
    if (r.left_out) s += ". " + std::to_string(r.left_out) + " buildings at the edges are left out";
    char more[120];
    if (r.flat) std::snprintf(more, sizeof more, ". No heights, so the ground is level");
    else std::snprintf(more, sizeof more, ". The ground lies %.0f to %.0f m above the sea", r.lowest, r.highest);
    s += more;
    if (seconds > 0.05) std::snprintf(more, sizeof more, ". Made in %.1f s", seconds), s += more;
    return s + ".";
}

} // namespace spline
